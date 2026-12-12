#pragma once

#include "strobe/core/containers/bitvec.hpp"
#include "strobe/core/graph/algorithms/topological_sort.hpp"
#include "strobe/core/graph/graph_builder.hpp"
#include "strobe/flowlog/compiler/lir.hpp"
#include <algorithm>
#include <cstddef>
#include <iterator>
#include <limits>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace strobe::flowlog::compiler {
namespace detail {

class Lifecycle {
  using Storage = frontend::Storage;
  using Access = ast::Access;
  using Bits = BitVector<>;
  using Operation = LIR::Operation;
  using Body = std::vector<Operation>;
  using RecordedOperations = Vector<Vector<std::optional<Operation>>>;
  using SegmentId = std::size_t;
  static constexpr SegmentId no_segment = std::numeric_limits<SegmentId>::max();

  struct LocationState {
    std::size_t constructions = 0;
    bool written = false;
    bool discarded = false;
    bool initialized_in_init = false;
    bool unconditional_construction = false;
  };

  struct SubmitSegment {
    Vector<Operation> operations;
    Vector<SegmentId> predecessors;
  };

public:
  explicit Lifecycle(const DIR &dir)
      : m_dir(dir), m_state(dir.oir.locations.size(), LocationState{}),
        m_init(dir.same_submit.nodeCount()),
        m_repeating(dir.same_submit.nodeCount()),
        m_segment(dir.same_submit.nodeCount(), no_segment) {
    const auto locations = dir.oir.locations;
    m_locations.reserve(locations.size());
    for (const auto &decl : locations) {
      const auto index = decl.location->index();
      const bool discarded = index < dir.discarded_at_boundary.size() &&
                             dir.discarded_at_boundary[index];
      m_locations.push_back(
          LIR::Location{decl, decl.location->storage(), discarded});
    }
  }

  LIR build() {
    place_phases(record_operations(m_dir.oir));
    project_dependencies();
    place_lifetimes();
    return LIR{
        .init = std::move(m_init_ops),
        .submit = finish_submit(),
        .shutdown = std::move(m_shutdown),
        .locations = std::move(m_locations),
    };
  }

private:
  Graph<LIR::Segment, LIR::Dependency> finish_submit() {
    GraphBuilder<LIR::Segment, LIR::Dependency> builder;
    for (auto &segment : m_submit) {
      builder.addNode(LIR::Segment{std::move(segment.operations)});
    }
    for (SegmentId i = 0; i < m_submit.size(); ++i) {
      for (const auto pred : m_submit[i].predecessors) {
        builder.addEdge(NodeId{pred}, NodeId{i});
      }
    }
    for (const auto &edge : m_dir.inter_submit) {
      if (m_repeating[*edge.source] && m_repeating[*edge.target] &&
          m_locations[edge.dependency.location->index()].storage !=
              Storage::Auto) {
        builder.addEdge(NodeId{m_segment[*edge.source]},
                        NodeId{m_segment[*edge.target]},
                        LIR::Dependency{edge.dependency});
      }
    }
    return builder.finish();
  }

  static const ast::Instruction *instruction(const Operation &op) {
    const auto *value = std::get_if<const ast::Instruction *>(&op.value);
    return value == nullptr ? nullptr : *value;
  }

  static ast::Location *target(const ast::Instruction &op, Access access) {
    for (const auto &arg : op.arguments()) {
      if (arg.kind() == ast::ReferenceKind::Location &&
          (arg.access() & access) != 0u) {
        return arg.location();
      }
    }
    return nullptr;
  }

  static ast::Location *discarded(const ast::Instruction &op) {
    return op.fn() ? nullptr : target(op, Access::Discards);
  }

  static Body lower_body(const std::vector<OIR::Operation> &body) {
    Body result;
    result.reserve(body.size());
    for (const auto &op : body) {
      if (auto lowered = lower_operation(op)) {
        result.push_back(std::move(*lowered));
      }
    }
    return result;
  }

  static std::optional<Operation> lower_operation(const OIR::Operation &op) {
    if (const auto *inst = std::get_if<const ast::Instruction *>(&op.value)) {
      const auto *result = target(**inst, Access::Constructs);
      return Operation{*inst, result && result->storage() == Storage::Static};
    }
    if (const auto *branch = std::get_if<OIR::Branch>(&op.value)) {
      return Operation{LIR::Branch{branch->condition, lower_body(branch->then_ops),
                                   lower_body(branch->else_ops)}};
    }
    if (const auto *loop = std::get_if<OIR::Loop>(&op.value)) {
      return Operation{LIR::Loop{loop->condition, lower_body(loop->body)}};
    }
    return std::nullopt;
  }

  template <typename Fn>
  static void for_each_access(const Operation &op, const Fn &visit) {
    if (const auto *inst = instruction(op)) {
      for (const auto &arg : inst->arguments()) {
        if (arg.kind() == ast::ReferenceKind::Location) {
          visit(*arg.location(), arg.access());
        }
      }
    } else if (const auto *branch = std::get_if<LIR::Branch>(&op.value)) {
      visit(*branch->condition, Access::Read);
      for (const auto &child : branch->then_ops) {
        for_each_access(child, visit);
      }
      for (const auto &child : branch->else_ops) {
        for_each_access(child, visit);
      }
    } else if (const auto *loop = std::get_if<LIR::Loop>(&op.value)) {
      visit(*loop->condition, Access::Read);
      for (const auto &child : loop->body) {
        for_each_access(child, visit);
      }
    }
  }

  RecordedOperations record_operations(const OIR &oir) {
    RecordedOperations recorded;
    recorded.reserve(oir.segments.size());
    for (const auto &segment : oir.segments) {
      auto &operations = recorded.emplace_back();
      operations.reserve(segment.operations.size());
      for (const auto &op : segment.operations) {
        auto &lowered = operations.emplace_back(lower_operation(op));
        if (!lowered) {
          continue;
        }
        if (const auto *inst = instruction(*lowered)) {
          if (const auto *result = target(*inst, Access::Constructs)) {
            m_state[result->index()].unconditional_construction = true;
          }
        }
        for_each_access(*lowered, [&](const ast::Location &loc, Access access) {
          auto &state = m_state[loc.index()];
          state.written |= (access & Access::Write) != 0u;
          state.discarded |= (access & Access::Discards) != 0u;
          state.constructions += (access & Access::Constructs) != 0u;
        });
      }
    }
    return recorded;
  }

  ast::Location *init_target(NodeId node, const Operation &op,
                             span<const NodeId> previous_definitions) const {
    const auto *inst = instruction(op);
    if (inst == nullptr ||
        (!inst->fn() &&
         inst->deferred_phase() != ast::DeferredPhase::InitEligible)) {
      return nullptr;
    }
    auto *result = target(*inst, Access::Constructs);
    if (result == nullptr || result->storage() == Storage::External) {
      return nullptr;
    }

    const auto &state = m_state[result->index()];
    if (state.constructions != 1) {
      return nullptr;
    }
    // An automatic result must have the same value on every submit.
    if (result->storage() == Storage::Auto &&
        (state.written || state.discarded ||
         std::ranges::any_of(previous_definitions, [&](NodeId definition) {
           return !m_init[*definition];
         }))) {
      return nullptr;
    }
    const auto &graph = m_dir.same_submit;
    for (const auto edge : graph.incoming(node)) {
      if (!m_init[*graph.src(edge)]) {
        return nullptr;
      }
    }
    for (const auto &arg : inst->arguments()) {
      if (arg.kind() == ast::ReferenceKind::Literal) {
        continue;
      }
      const auto access = arg.access();
      if ((access & (Access::Write | Access::Destructs | Access::Discards)) !=
          0u) {
        return nullptr;
      }
      if ((access & Access::Read) == 0u) {
        continue;
      }
      const auto *loc = arg.location();
      if (loc->storage() == Storage::External ||
          m_state[loc->index()].written ||
          std::ranges::none_of(graph.incoming(node), [&](EdgeId edge) {
            const auto &dependency = graph.get(edge);
            return dependency.kind == DIR::DependencyKind::Value &&
                   dependency.location == loc;
          })) {
        return nullptr;
      }
    }
    return result;
  }

  void place_phases(RecordedOperations original) {
    const auto &graph = m_dir.same_submit;
    Vector<Vector<NodeId>> previous_definitions(graph.nodeCount(),
                                                Vector<NodeId>{});
    for (const auto &edge : m_dir.inter_submit) {
      if (edge.dependency.kind == DIR::DependencyKind::Value) {
        previous_definitions[*edge.target].push_back(edge.source);
      }
    }

    for (const auto node : graph::topological_sort(graph)) {
      const auto &position = graph.get(node);
      auto &op = original[position.segment][position.index];
      if (!op) {
        continue;
      }
      if (const auto *result =
              init_target(node, *op, previous_definitions[*node])) {
        m_init.set(*node);
        m_state[result->index()].initialized_in_init = true;
        op->lazy = false;
        m_init_ops.push_back(std::move(*op));
      }
    }

    Bits used_in_submit(m_state.size());
    Vector<SegmentId> segment_ids(original.size(), no_segment);
    for (std::size_t i = 0; i < graph.nodeCount(); ++i) {
      if (m_init[i]) {
        continue;
      }
      const auto &position = graph.get(NodeId{i});
      auto &op = original[position.segment][position.index];
      if (!op) {
        continue;
      }
      auto &id = segment_ids[position.segment];
      if (id == no_segment) {
        id = m_submit.size();
        m_submit.emplace_back();
      }
      m_segment[i] = id;
      if (!op->lazy) {
        m_repeating.set(i);
      }
      for_each_access(*op, [&](const ast::Location &loc, Access) {
        used_in_submit.set(loc.index());
      });
      m_submit[id].operations.push_back(std::move(*op));
    }

    used_in_submit.for_each_set_bit([&](std::size_t index) {
      if (m_state[index].initialized_in_init) {
        m_locations[index].storage = Storage::Static;
      }
    });
  }

  void project_dependencies() {
    const auto &graph = m_dir.same_submit;
    for (std::size_t i = 0; i < graph.edgeCount(); ++i) {
      const EdgeId edge{i};
      const auto source = m_segment[*graph.src(edge)];
      const auto target = m_segment[*graph.dst(edge)];
      if (source != no_segment && target != no_segment && source != target) {
        m_submit[target].predecessors.push_back(source);
      }
    }
    for (auto &segment : m_submit) {
      auto &preds = segment.predecessors;
      std::ranges::sort(preds);
      const auto duplicates = std::ranges::unique(preds);
      preds.resize(preds.size() - duplicates.size());
    }
  }

  static void mark_use(Bits &live, const Bits &tracked,
                       const ast::Location &loc) {
    if (tracked[loc.index()]) {
      live.set(loc.index());
    }
  }

  static void transfer_instruction(const ast::Instruction &op, Bits &live,
                                   const Bits &tracked) {
    if (const auto *result = target(op, Access::Constructs)) {
      live.reset(result->index());
    }
    for (const auto &arg : op.arguments()) {
      if (arg.kind() == ast::ReferenceKind::Location &&
          (arg.access() & (Access::Read | Access::Write | Access::Discards |
                           Access::Destructs)) != 0u) {
        mark_use(live, tracked, *arg.location());
      }
    }
  }

  // Carry body uses across the backedge. Each location's liveness transfers
  // independently, so merging the body entry once closes this loop.
  static Bits loop_entry(const LIR::Loop &loop, const Bits &live_after,
                         const Bits &tracked) {
    Bits entry = live_after;
    mark_use(entry, tracked, *loop.condition);
    Bits body_entry = entry;
    analyze_body(loop.body, body_entry, tracked);
    return entry | body_entry;
  }

  static void analyze_body(const Body &body, Bits &live, const Bits &tracked) {
    for (auto it = body.rbegin(); it != body.rend(); ++it) {
      if (const auto *inst = instruction(*it)) {
        transfer_instruction(*inst, live, tracked);
      } else if (const auto *branch = std::get_if<LIR::Branch>(&it->value)) {
        Bits other = live;
        analyze_body(branch->then_ops, live, tracked);
        analyze_body(branch->else_ops, other, tracked);
        live |= other;
        mark_use(live, tracked, *branch->condition);
      } else if (const auto *loop = std::get_if<LIR::Loop>(&it->value)) {
        live = loop_entry(*loop, live, tracked);
      }
    }
  }

  Operation lifetime_end(std::size_t index, bool if_constructed = false) const {
    return {LIR::LifetimeEnd{m_locations[index].declaration.location,
                             if_constructed}};
  }

  void prepend_ends(Body &body, const Bits &ends) const {
    Body result;
    ends.for_each_set_bit([&](std::size_t index) {
      result.push_back(lifetime_end(index, true));
    });
    if (!result.empty()) {
      result.insert(result.end(), std::make_move_iterator(body.begin()),
                    std::make_move_iterator(body.end()));
      body = std::move(result);
    }
  }

  template <typename Ops>
  void place_ends(Ops &operations, Bits &live, const Bits &tracked) const {
    Ops reversed;
    for (std::size_t i = operations.size(); i != 0; --i) {
      auto &op = operations[i - 1];
      if (const auto *inst = instruction(op)) {
        if (const auto *discard = discarded(*inst)) {
          const auto index = discard->index();
          if (tracked[index]) {
            reversed.push_back(lifetime_end(index));
            live.set(index);
            continue;
          }
        }
        for (const auto &arg : inst->arguments()) {
          if (arg.kind() != ast::ReferenceKind::Location) {
            continue;
          }
          const auto index = arg.location()->index();
          if (tracked[index] && !live[index]) {
            reversed.push_back(lifetime_end(index));
            live.set(index);
          }
        }
        transfer_instruction(*inst, live, tracked);
      } else if (auto *branch = std::get_if<LIR::Branch>(&op.value)) {
        Bits then_live = live;
        Bits else_live = live;
        place_ends(branch->then_ops, then_live, tracked);
        place_ends(branch->else_ops, else_live, tracked);
        live = then_live | else_live;
        mark_use(live, tracked, *branch->condition);
        prepend_ends(branch->then_ops, live - then_live);
        prepend_ends(branch->else_ops, live - else_live);
      } else if (auto *loop = std::get_if<LIR::Loop>(&op.value)) {
        Bits entry = loop_entry(*loop, live, tracked);
        (entry - live).for_each_set_bit([&](std::size_t index) {
          reversed.push_back(lifetime_end(index, true));
        });
        Bits body_live = entry;
        place_ends(loop->body, body_live, tracked);
        live = std::move(entry);
      }
      reversed.push_back(std::move(op));
    }
    std::ranges::reverse(reversed);
    operations = std::move(reversed);
  }

  Vector<SegmentId> final_users(span<const SegmentId> users,
                                std::size_t segment_count) const {
    if (users.size() <= 1) {
      return Vector<SegmentId>(users);
    }

    // The projected graph follows recording order. Mark predecessors of each
    // user while walking backwards to find the incomparable final users.
    Bits precedes_user(segment_count);
    Vector<SegmentId> final;
    std::size_t remaining = users.size();
    for (SegmentId i = users.back() + 1; i != 0; --i) {
      const auto segment = i - 1;
      const bool uses_location =
          remaining != 0 && users[remaining - 1] == segment;
      if (uses_location) {
        --remaining;
        if (!precedes_user[segment]) {
          final.push_back(segment);
        }
      }
      if (uses_location || precedes_user[segment]) {
        for (const auto pred : m_submit[segment].predecessors) {
          precedes_user.set(pred);
        }
      }
    }
    std::ranges::reverse(final);
    return final;
  }

  SegmentId unique_join(span<const SegmentId> users,
                        std::size_t segment_count) const {
    Bits common(segment_count);
    common.set_all();
    for (const auto user : users) {
      Bits reachable(segment_count);
      reachable.set(user);
      for (SegmentId segment = user + 1; segment < segment_count; ++segment) {
        if (std::ranges::any_of(
                m_submit[segment].predecessors,
                [&](SegmentId pred) { return reachable[pred]; })) {
          reachable.set(segment);
        }
      }
      common &= reachable;
      if (common.none()) {
        return no_segment;
      }
    }

    SegmentId first = no_segment;
    for (SegmentId segment = users.back() + 1; segment < segment_count;
         ++segment) {
      if (!common[segment] ||
          std::ranges::any_of(m_submit[segment].predecessors,
                              [&](SegmentId pred) { return common[pred]; })) {
        continue;
      }
      if (first != no_segment) {
        return no_segment;
      }
      first = segment;
    }
    return first;
  }

  void place_submit_lifetimes(const Bits &submit_locals) {
    const auto count = m_submit.size();
    Vector<Vector<SegmentId>> users(m_state.size(), Vector<SegmentId>{});
    for (SegmentId segment = 0; segment < count; ++segment) {
      for (const auto &op : m_submit[segment].operations) {
        for_each_access(op, [&](const ast::Location &loc, Access) {
          const auto index = loc.index();
          if (submit_locals[index] &&
              (users[index].empty() || users[index].back() != segment)) {
            users[index].push_back(segment);
          }
        });
      }
    }

    Vector<Vector<std::size_t>> local_ends(count, Vector<std::size_t>{});
    Vector<Vector<Operation>> join_ends(count, Vector<Operation>{});
    submit_locals.for_each_set_bit([&](std::size_t index) {
      auto final = final_users(users[index], count);
      if (final.empty()) {
        return;
      }
      if (final.size() == 1) {
        local_ends[final.front()].push_back(index);
        return;
      }

      auto end =
          lifetime_end(index, !m_state[index].unconditional_construction);
      const auto join = unique_join(final, count);
      if (join != no_segment) {
        join_ends[join].push_back(std::move(end));
      } else {
        auto &cleanup = m_submit.emplace_back();
        cleanup.predecessors = std::move(final);
        cleanup.operations.push_back(std::move(end));
      }
    });

    for (SegmentId segment = 0; segment < count; ++segment) {
      auto &operations = m_submit[segment].operations;
      if (!local_ends[segment].empty()) {
        Bits tracked(m_state.size());
        for (const auto index : local_ends[segment]) {
          tracked.set(index);
        }
        Bits live(m_state.size());
        place_ends(operations, live, tracked);
      }
      auto &prefix = join_ends[segment];
      if (!prefix.empty()) {
        prefix.reserve(prefix.size() + operations.size());
        for (auto &op : operations) {
          prefix.push_back(std::move(op));
        }
        operations = std::move(prefix);
      }
    }
  }

  void place_lifetimes() {
    Bits init_locals(m_state.size());
    Bits submit_locals(m_state.size());
    for (std::size_t i = m_state.size(); i != 0; --i) {
      const auto index = i - 1;
      const auto &state = m_state[index];
      if (state.constructions == 0) {
        continue;
      }
      const auto storage = m_locations[index].storage;
      if (storage == Storage::Static) {
        m_shutdown.push_back(lifetime_end(index, !state.initialized_in_init));
      } else if (storage == Storage::Auto) {
        (state.initialized_in_init ? init_locals : submit_locals).set(index);
      }
    }

    Bits live(m_state.size());
    place_ends(m_init_ops, live, init_locals);
    place_submit_lifetimes(submit_locals);
  }

  const DIR &m_dir;
  Vector<Operation> m_init_ops;
  Vector<SubmitSegment> m_submit;
  Vector<Operation> m_shutdown;
  Vector<LIR::Location> m_locations;
  Vector<LocationState> m_state;
  Bits m_init;
  Bits m_repeating;
  Vector<SegmentId> m_segment;
};

} // namespace detail

[[nodiscard]] inline LIR lifecycle(const DIR &dir) {
  ZoneScopedN("flowlog::lifecycle");
  return detail::Lifecycle(dir).build();
}

} // namespace strobe::flowlog::compiler
