#include "strobe/flowlog/compiler/device_dependency_analysis.hpp"
#include "strobe/core/containers/hash_map.hpp"
#include "strobe/core/graph/graph_builder.hpp"
#include <algorithm>
#include <stdexcept>
#include <utility>
#include <variant>
#include <vector>

namespace strobe::flowlog::compiler {
namespace {

using Kind = ast::IntrinsicKind;
using EventKind = DDIR::EventKind;
using OrderKind = DDIR::OrderKind;
using IntrinsicId = DDIR::IntrinsicId;
using SubmissionId = DDIR::SubmissionId;

struct Command;
using Commands = std::vector<Command>;

struct Branch {
  const OIR::Operation *origin;
  Commands then_commands;
  Commands else_commands;
};

struct Loop {
  const OIR::Operation *origin;
  Commands body;
};

struct Command {
  std::variant<IntrinsicId, Branch, Loop> value;
};

struct CommandBuffer {
  Commands commands;
  bool submitted = false;
};

using Recordings = HashMap<const ast::DeviceObject *, CommandBuffer>;

struct Position {
  std::uint32_t segment;
  std::uint32_t operation;
  bool in_control_flow = false;
  bool in_loop = false;
};

struct BufferUsers {
  Vector<NodeId> writers{};
  Vector<NodeId> readers{};
  Vector<NodeId> first_writers{};
  Vector<NodeId> first_readers{};
  bool written_on_all_paths = false;
};

using Frontier = HashMap<const ast::DeviceObject *, BufferUsers>;

struct Queue {
  NodeId previous_submit;
  Frontier buffers{};
};

void merge_users(Vector<NodeId> &target, const Vector<NodeId> &source) {
  for (const auto node : source) {
    if (!std::ranges::contains(target, node)) {
      target.push_back(node);
    }
  }
}

void merge_frontiers(Frontier &target, const Frontier &source) {
  for (auto [buffer, users] : target) {
    if (!source.contains(buffer)) {
      users.written_on_all_paths = false;
    }
  }
  for (const auto [buffer, users] : source) {
    auto &merged = target[buffer];
    merge_users(merged.writers, users.writers);
    merge_users(merged.readers, users.readers);
    merge_users(merged.first_writers, users.first_writers);
    merge_users(merged.first_readers, users.first_readers);
    merged.written_on_all_paths &= users.written_on_all_paths;
  }
}

class DeviceDependencyAnalysis {
public:
  DDIR build(const OIR &oir) {
    for (std::uint32_t s = 0; s < oir.segments.size(); ++s) {
      record_body(oir.segments[s].operations, Position{s, 0}, m_commands);
    }
    auto discards = boundary_discards();
    auto inter_submit = inter_submit_dependencies();
    return {std::move(m_intrinsics), std::move(m_submissions), m_order.finish(),
            std::move(m_dependencies), std::move(inter_submit),
            std::move(discards)};
  }

private:
  Vector<ast::Intrinsic::DiscardBuffer> boundary_discards() const {
    Vector<ast::Intrinsic::DiscardBuffer> result;
    for (IntrinsicId id = 0; id < m_intrinsics.size(); ++id) {
      const auto &record = m_intrinsics[id];
      if (record.in_control_flow ||
          record.intrinsic->kind() != Kind::DiscardBuffer) {
        continue;
      }
      const auto &discard = record.intrinsic->get<ast::Intrinsic::DiscardBuffer>();
      const auto range = m_access_ranges.find(discard.buffer);
      if (range != m_access_ranges.end()) {
        const auto [first, last] = (*range).second;
        if (id < first || id > last) {
          result.push_back(discard);
        }
      }
    }
    return result;
  }

  Vector<DDIR::MemoryDependency> inter_submit_dependencies() const {
    Vector<DDIR::MemoryDependency> result;
    for (const auto [queue, state] : m_queues) {
      for (const auto &[buffer, users] : state.buffers) {
        // A previous-frame write conflicts with the first reads and writes.
        // Previous-frame reads only conflict with the first possible writes.
        for (const auto writer : users.writers) {
          for (const auto target : users.first_readers) {
            result.push_back({writer, target, buffer});
          }
          for (const auto target : users.first_writers) {
            result.push_back({writer, target, buffer});
          }
        }
        for (const auto reader : users.readers) {
          for (const auto target : users.first_writers) {
            result.push_back({reader, target, buffer});
          }
        }
      }
    }
    return result;
  }

  void record_body(span<const OIR::Operation> body, Position position,
                   Recordings &recordings) {
    for (std::uint32_t i = 0; i < body.size(); ++i) {
      if (!position.in_control_flow) {
        position.operation = i;
      }
      const auto *next = i + 1 < body.size() ? &body[i + 1] : nullptr;
      record(body[i], next, position, recordings);
    }
  }

  void record(const OIR::Operation &op, const OIR::Operation *next,
              Position position, Recordings &recordings) {
    if (const auto *intrinsic =
            std::get_if<const ast::Intrinsic *>(&op.value)) {
      record_intrinsic(**intrinsic, op, next, position, recordings);
    } else if (const auto *branch = std::get_if<OIR::Branch>(&op.value)) {
      position.in_control_flow = true;
      Recordings then_recordings;
      Recordings else_recordings;
      record_body(branch->then_ops, position, then_recordings);
      record_body(branch->else_ops, position, else_recordings);
      for (auto [cmd, entry] : then_recordings) {
        auto other = else_recordings.find(cmd);
        Commands else_commands;
        if (other != else_recordings.end()) {
          else_commands = std::move((*other).second.commands);
        }
        record_command(
            recordings, cmd,
            {Branch{&op, std::move(entry.commands), std::move(else_commands)}});
      }
      for (auto [cmd, entry] : else_recordings) {
        if (!then_recordings.contains(cmd)) {
          record_command(recordings, cmd,
                         {Branch{&op, {}, std::move(entry.commands)}});
        }
      }
    } else if (const auto *loop = std::get_if<OIR::Loop>(&op.value)) {
      position.in_control_flow = true;
      position.in_loop = true;
      Recordings body_recordings;
      record_body(loop->body, position, body_recordings);
      for (auto [cmd, entry] : body_recordings) {
        record_command(recordings, cmd, {Loop{&op, std::move(entry.commands)}});
      }
    }
  }

  void record_intrinsic(const ast::Intrinsic &intrinsic,
                        const OIR::Operation &op, const OIR::Operation *next,
                        Position position, Recordings &recordings) {
    const auto id = static_cast<IntrinsicId>(m_intrinsics.size());
    m_intrinsics.push_back({&intrinsic, position.segment, position.operation,
                            &op, next, position.in_control_flow});

    switch (intrinsic.kind()) {
    case Kind::BufferAccess:
      record_command(recordings,
                     intrinsic.get<ast::Intrinsic::BufferAccess>().cmd, {id});
      break;
    case Kind::BarrierAt:
      if (position.in_loop) {
        throw std::runtime_error(
            "Flowlog barrier_at inside a loop is not supported");
      }
      record_command(recordings, intrinsic.get<ast::Intrinsic::BarrierAt>().cmd,
                     {id});
      break;
    case Kind::QueueSubmit:
      if (position.in_control_flow) {
        throw std::runtime_error(
            "Flowlog queue submission inside control flow is not supported");
      }
      submit(intrinsic.get<ast::Intrinsic::QueueSubmit>(), id);
      break;
    default:
      break;
    }
  }

  static void record_command(Recordings &recordings,
                             const ast::DeviceObject *cmd, Command command) {
    auto &recording = recordings[cmd];
    if (recording.submitted) {
      throw std::runtime_error("Flowlog device command recorded after submit");
    }
    recording.commands.push_back(std::move(command));
  }

  void submit(ast::Intrinsic::QueueSubmit info, IntrinsicId origin) {
    auto &recording = m_commands[info.cmd];
    if (recording.submitted) {
      throw std::runtime_error(
          "Flowlog command buffer submitted more than once");
    }
    recording.submitted = true;

    const auto id = static_cast<SubmissionId>(m_submissions.size());
    const auto begin =
        m_order.addNode(DDIR::Event{EventKind::SubmissionBegin, origin, id});
    auto &queue = m_queues[info.queue];
    if (queue.previous_submit) {
      m_order.addEdge(queue.previous_submit, begin, OrderKind::QueueOrder);
    }
    queue.previous_submit = begin;

    const auto previous = build_commands(
        recording.commands, begin, OrderKind::CommandOrder, id, queue.buffers);
    const auto completion =
        m_order.addNode(DDIR::Event{EventKind::SubmissionComplete, origin, id});
    m_order.addEdge(previous, completion, OrderKind::CommandOrder);
    m_submissions.push_back({info, begin, completion});
  }

  NodeId build_commands(const Commands &commands, NodeId previous,
                        OrderKind edge, SubmissionId submission,
                        Frontier &frontier) {
    for (const auto &command : commands) {
      if (const auto *id = std::get_if<IntrinsicId>(&command.value)) {
        const auto &intrinsic = *m_intrinsics[*id].intrinsic;
        const auto kind = intrinsic.kind() == Kind::BufferAccess
                              ? EventKind::BufferAccess
                              : EventKind::Barrier;
        const auto event = m_order.addNode(DDIR::Event{kind, *id, submission});
        m_order.addEdge(previous, event, edge);
        if (kind == EventKind::BufferAccess) {
          add_access(frontier, event, *id,
                     intrinsic.get<ast::Intrinsic::BufferAccess>());
        }
        previous = event;
      } else if (const auto *branch = std::get_if<Branch>(&command.value)) {
        const auto entry = m_order.addNode(
            DDIR::Event{EventKind::Branch, branch->origin, submission});
        m_order.addEdge(previous, entry, edge);
        auto then_frontier = frontier;
        const auto then_end =
            build_commands(branch->then_commands, entry, OrderKind::Then,
                           submission, then_frontier);
        const auto else_end =
            build_commands(branch->else_commands, entry, OrderKind::Else,
                           submission, frontier);
        merge_frontiers(frontier, then_frontier);
        const auto join = m_order.addNode(
            DDIR::Event{EventKind::Join, branch->origin, submission});
        m_order.addEdge(then_end, join,
                        branch->then_commands.empty()
                            ? OrderKind::Then
                            : OrderKind::CommandOrder);
        m_order.addEdge(else_end, join,
                        branch->else_commands.empty()
                            ? OrderKind::Else
                            : OrderKind::CommandOrder);
        previous = join;
      } else {
        const auto &loop = std::get<Loop>(command.value);
        const auto entry = m_order.addNode(
            DDIR::Event{EventKind::Loop, loop.origin, submission});
        m_order.addEdge(previous, entry, edge);
        auto body_frontier = frontier;
        const auto body_end = build_commands(
            loop.body, entry, OrderKind::LoopBody, submission, body_frontier);
        merge_frontiers(frontier, body_frontier);
        const auto join = m_order.addNode(
            DDIR::Event{EventKind::Join, loop.origin, submission});
        m_order.addEdge(entry, join, OrderKind::LoopSkip);
        m_order.addEdge(body_end, join, OrderKind::CommandOrder);
        previous = join;
      }
      edge = OrderKind::CommandOrder;
    }
    return previous;
  }

  void add_access(Frontier &frontier, NodeId node, IntrinsicId origin,
                  const ast::Intrinsic::BufferAccess &access) {
    if (access.access == intrinsics::no_access) {
      return;
    }
    constexpr auto writes = intrinsics::shader_storage_write |
                            intrinsics::color_attachment_write |
                            intrinsics::depth_stencil_attachment_write |
                            intrinsics::transfer_write |
                            intrinsics::host_write | intrinsics::memory_write;
    auto range = m_access_ranges.try_emplace(access.buffer, origin, origin).first;
    auto &[first, last] = (*range).second;
    first = std::min(first, origin);
    last = std::max(last, origin);

    const bool writes_buffer = (access.access & writes) != 0;
    auto &users = frontier[access.buffer];
    if (!users.written_on_all_paths) {
      auto &first_users =
          writes_buffer ? users.first_writers : users.first_readers;
      first_users.push_back(node);
    }
    for (const auto writer : users.writers) {
      m_dependencies.push_back({writer, node, access.buffer});
    }
    if (!writes_buffer) {
      users.readers.push_back(node);
      return;
    }
    for (NodeId reader : users.readers) {
      m_dependencies.push_back({reader, node, access.buffer});
    }
    users.readers.clear();
    users.writers.clear();
    users.writers.push_back(node);
    users.written_on_all_paths = true;
  }

  Vector<DDIR::RecordedIntrinsic> m_intrinsics;
  Vector<DDIR::Submission> m_submissions;
  Vector<DDIR::MemoryDependency> m_dependencies;
  GraphBuilder<DDIR::Event, OrderKind> m_order;
  Recordings m_commands;
  HashMap<const ast::DeviceObject *, Queue> m_queues;
  HashMap<const ast::DeviceObject *, std::pair<IntrinsicId, IntrinsicId>>
      m_access_ranges;
};

} // namespace

DDIR analyze_device_dependencies(const OIR &oir) {
  ZoneScopedN("flowlog::analyze_device_dependencies");
  return DeviceDependencyAnalysis{}.build(oir);
}

} // namespace strobe::flowlog::compiler
