#pragma once

#include "strobe/core/containers/bitvec.hpp"
#include "strobe/core/containers/hash_map.hpp"
#include "strobe/flowlog/compiler/cdir.hpp"
#include "strobe/flowlog/compiler/sir.hpp"
#include "strobe/flowlog/compiler/tir.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace strobe::flowlog::compiler {
namespace detail {

class ModuleVariableExpansion {
  using Storage = frontend::Storage;
  using Access = ast::Access;
  using Source = SIR::DependencySource;
  using ResourceId = SIR::resource_id;
  using SlotId = SIR::slot_id;

  struct Users {
    Vector<SlotId> all{};
    Vector<SlotId> lazy{};
  };

  struct ReuseFrontier {
    Vector<SlotId> first{};
    Vector<SlotId> last{};
  };

  struct BufferBinding {
    const ast::Location *buffer = nullptr;
    Vector<const ast::Location *> descriptors{};
    bool ambiguous = false;
    bool discarded = false;
  };

public:
  ModuleVariableExpansion(const TIR &tir, std::uint32_t host_pipeline_depth,
                          std::uint32_t device_pipeline_depth)
      : m_tir(tir), m_host_pipeline_depth(host_pipeline_depth),
        m_device_pipeline_depth(device_pipeline_depth),
        m_slots(tir.locations.size(), Vector<ResourceId>{}),
        m_rotation_periods(tir.locations.size(), std::uint32_t{0}),
        m_device_bindings(tir.locations.size(), std::uint32_t{0}),
        m_descriptor_buffers(tir.locations.size(), nullptr),
        m_stable_jobs(tir.submit.nodeCount(), std::nullopt) {}

  SIR build(const DDIR &ddir, const CDIR &cdir) {
    plan_device_rotation(ddir, cdir);
    build_externals();
    build_entry(0);
    plan_host_rotation(m_sir.entries.front());
    const auto count = entry_count();
    for (SIR::entry_id i = 1; i < count; ++i) {
      build_entry(i);
    }
    build_submit_dependencies();
    build_external_dependencies();
    // An init-only buffer may be used during submit through its descriptor.
    for (std::size_t loc = 0; loc < m_slots.size(); ++loc) {
      if (m_device_bindings[loc]) {
        for (auto slot = m_slots[loc].size(); slot < m_rotation_periods[loc];
             ++slot) {
          require_slot(loc, slot);
        }
      }
    }
    build_init();
    build_shutdown();
    for (auto &submit : m_sir.submits) {
      sort_unique(submit.dependencies);
    }
    return std::move(m_sir);
  }

private:
  template <typename Range> static void sort_unique(Range &values) {
    std::ranges::sort(values);
    const auto duplicates = std::ranges::unique(values);
    values.resize(values.size() - duplicates.size());
  }

  static bool can_rotate(const LIR::Location &location) {
    return location.storage == Storage::Auto ||
           (location.storage == Storage::Static &&
            location.discarded_at_boundary);
  }

  static bool accesses(const CDIR::HostOperation &host,
                       const ast::Location *location, Access access) {
    const auto *inst = std::get<const ast::Instruction *>(host.operation->value);
    return std::ranges::any_of(inst->arguments(), [&](const ast::Reference &arg) {
      return arg.kind() == ast::ReferenceKind::Location &&
             arg.location() == location && (arg.access() & access) != 0u;
    });
  }

  const ast::Location *frame_completion(const DDIR &ddir,
                                        const CDIR &cdir) const {
    // A single queue submission per frame makes its timepoint the frame's
    // completion. The wait and submit share the location selected per entry.
    if (ddir.submissions.size() != 1) {
      return nullptr;
    }
    const auto &submit = ddir.submissions.front();
    const auto origin =
        std::get<DDIR::IntrinsicId>(ddir.order.get(submit.begin).origin);
    const ast::Location *location = nullptr;
    DDIR::IntrinsicId bound_at = 0;
    for (const auto id : cdir.bindings) {
      if (id >= origin) {
        break;
      }
      const auto &intrinsic = *ddir.intrinsics[id].intrinsic;
      if (intrinsic.kind() == ast::IntrinsicKind::BindTimepoint &&
          !ddir.intrinsics[id].in_control_flow) {
        const auto &binding = intrinsic.get<ast::Intrinsic::BindTimepoint>();
        if (binding.timepoint == submit.info.timepoint) {
          location = binding.location;
          bound_at = id;
        }
      }
    }
    if (!location) {
      return nullptr;
    }
    if (!accesses(cdir.submits.front(), location, Access::Write)) {
      return nullptr;
    }
    for (const auto &wait : cdir.fence_waits) {
      if (wait.origin <= bound_at || wait.origin >= origin) {
        continue;
      }
      const auto &intrinsic = ddir.intrinsics[wait.origin].intrinsic
                                  ->get<ast::Intrinsic::FenceWait>();
      const auto &ops = m_tir.submit.get(wait.wait.task).operations;
      const bool unconditional = std::ranges::any_of(
          ops, [&](const LIR::Operation &op) { return &op == wait.wait.operation; });
      if (unconditional && intrinsic.timepoint == submit.info.timepoint &&
          accesses(wait.wait, location, Access::Read)) {
        return location;
      }
    }
    return nullptr;
  }

  auto collect_buffer_bindings(const DDIR &ddir, const CDIR &cdir) {
    using Intrinsic = ast::Intrinsic;
    using Kind = ast::IntrinsicKind;
    HashMap<const ast::DeviceObject *, BufferBinding> buffers;
    for (const auto id : cdir.bindings) {
      const auto &record = ddir.intrinsics[id];
      const auto &intrinsic = *record.intrinsic;
      if (intrinsic.kind() == Kind::BindBuffer) {
        const auto &bind = intrinsic.get<Intrinsic::BindBuffer>();
        auto &binding = buffers[bind.buffer];
        binding.ambiguous |= binding.buffer || record.in_control_flow;
        binding.buffer = bind.location;
        ++m_device_bindings[bind.location->index()];
      } else if (intrinsic.kind() == Kind::BindBufferDescriptor) {
        const auto &bind = intrinsic.get<Intrinsic::BindBufferDescriptor>();
        auto &binding = buffers[bind.buffer];
        binding.ambiguous |= record.in_control_flow;
        binding.descriptors.push_back(bind.location);
        ++m_device_bindings[bind.location->index()];
      } else if (intrinsic.kind() == Kind::BindTimepoint) {
        const auto &bind = intrinsic.get<Intrinsic::BindTimepoint>();
        ++m_device_bindings[bind.location->index()];
      }
    }
    for (const auto &discard : ddir.boundary_discards) {
      auto &binding = buffers[discard.buffer];
      binding.discarded |= binding.buffer == discard.serial;
    }
    return buffers;
  }

  void plan_device_rotation(const DDIR &ddir, const CDIR &cdir) {
    const auto buffers = collect_buffer_bindings(ddir, cdir);
    const auto *completion = frame_completion(ddir, cdir);
    const auto can_rotate_buffer = [&](const DDIR::MemoryDependency &hazard) {
      const auto it = buffers.find(hazard.buffer);
      if (it == buffers.end()) {
        return false;
      }
      const auto &binding = (*it).second;
      if (!binding.buffer || binding.ambiguous || !binding.discarded) {
        return false;
      }
      const auto index = binding.buffer->index();
      const auto &location = m_tir.locations[index];
      return m_device_bindings[index] == 1 &&
             location.storage == Storage::Static && can_rotate(location) &&
             std::ranges::all_of(binding.descriptors, [&](const auto *descriptor) {
               const auto index = descriptor->index();
               return m_device_bindings[index] == 1 &&
                      m_tir.locations[index].storage != Storage::External;
             });
    };

    // The existing fence gates the entire submission. If a carried hazard
    // still needs the preceding frame, rotating other buffers cannot help.
    const bool pipeline =
        completion && m_device_bindings[completion->index()] == 1 &&
        m_tir.locations[completion->index()].storage == Storage::Static &&
        can_rotate(m_tir.locations[completion->index()]) &&
        std::ranges::all_of(ddir.inter_submit_dependencies, can_rotate_buffer);
    const auto distance = pipeline ? m_device_pipeline_depth : std::uint32_t{1};
    if (completion) {
      m_rotation_periods[completion->index()] = distance;
    }
    for (const auto &hazard : ddir.memory_dependencies) {
      m_sir.device_dependencies.push_back(
          {hazard.source, hazard.target, hazard.buffer, 0});
    }
    for (const auto &hazard : ddir.inter_submit_dependencies) {
      m_sir.device_dependencies.push_back(
          {hazard.source, hazard.target, hazard.buffer, distance});
      if (distance > 1) {
        const auto &binding = (*buffers.find(hazard.buffer)).second;
        m_rotation_periods[binding.buffer->index()] = distance;
        for (const auto *descriptor : binding.descriptors) {
          m_rotation_periods[descriptor->index()] = distance;
          m_descriptor_buffers[descriptor->index()] = binding.buffer;
        }
      }
    }
  }

  SIR::entry_id entry_count() const {
    std::uint64_t count = 1;
    for (const auto period : m_rotation_periods) {
      if (period > 1) {
        count = std::lcm(count, std::uint64_t{period});
        if (count > std::numeric_limits<SIR::entry_id>::max()) {
          throw std::overflow_error(
              "Flowlog submit entry cycle exceeds the entry ID range");
        }
      }
    }
    return static_cast<SIR::entry_id>(count);
  }

  ResourceId require_slot(std::size_t location, std::size_t ordinal) {
    auto &slots = m_slots[location];
    if (ordinal == slots.size()) {
      const auto resource = static_cast<ResourceId>(m_sir.resources.size());
      m_sir.resources.push_back({resource, m_tir.locations[location]});
      slots.push_back(resource);
    }
    return slots[ordinal];
  }

  SlotId add_submit(std::optional<SIR::job_id> job) {
    const auto slot = static_cast<SlotId>(m_sir.submits.size());
    auto &submit = m_sir.submits.emplace_back();
    submit.job = job;
    if (job) {
      submit.publish_slots.push_back(slot);
    }
    return slot;
  }

  void build_externals() {
    for (const auto &location : m_tir.locations) {
      if (location.storage == Storage::External) {
        const auto *decl = location.declaration.location;
        m_sir.externals.push_back({std::string(decl->symbol()),
                                   require_slot(decl->index(), 0),
                                   add_submit(std::nullopt)});
      }
    }
  }

  SIR::invocation_id add_invocation(SIR::Invocation op) {
    const auto index =
        static_cast<SIR::invocation_id>(m_sir.invocations.size());
    m_sir.invocations.push_back(std::move(op));
    return index;
  }

  static bool constructs(const ast::Reference &arg) {
    return arg.kind() == ast::ReferenceKind::Location &&
           (arg.access() & Access::Constructs) != 0u;
  }

  jit::FnCapture to_bool(const ast::Location &condition) const {
    const auto &fn =
        m_tir.locations[condition.index()].declaration.type->to_bool;
    if (!fn) {
      throw std::logic_error("Flowlog condition has no boolean conversion");
    }
    return *fn;
  }

  template <typename Resolve>
  SIR::invocation_id instantiate(const LIR::Operation &op,
                                 const Resolve &resolve,
                                 Vector<ResourceId> &lazy_accesses) {
    if (const auto *instruction =
            std::get_if<const ast::Instruction *>(&op.value)) {
      if ((*instruction)->deferred_phase()) {
        const auto result =
            resolve(*(*instruction)->arguments().front().location());
        if (op.lazy) {
          lazy_accesses.push_back(result);
        }
        return add_invocation(
            {SIR::DeferredDefinition{*instruction, result, op.lazy}});
      }
      SIR::Call call{
          .fn = (*instruction)->fn(), .result = std::nullopt, .lazy = op.lazy};
      call.arguments.reserve((*instruction)->arguments().size());
      for (const auto &arg : (*instruction)->arguments()) {
        if (arg.kind() == ast::ReferenceKind::Literal) {
          call.arguments.push_back(arg.literal());
          continue;
        }
        const auto resource = resolve(*arg.location());
        call.arguments.push_back(resource);
        if (constructs(arg)) {
          call.result = resource;
        }
        if (op.lazy) {
          lazy_accesses.push_back(resource);
        }
      }
      return add_invocation({std::move(call)});
    }
    if (const auto *branch = std::get_if<LIR::Branch>(&op.value)) {
      return add_invocation({SIR::Branch{
          resolve(*branch->condition), to_bool(*branch->condition),
          instantiate_body(branch->then_ops, resolve, lazy_accesses),
          instantiate_body(branch->else_ops, resolve, lazy_accesses)}});
    }
    if (const auto *loop = std::get_if<LIR::Loop>(&op.value)) {
      return add_invocation(
          {SIR::Loop{resolve(*loop->condition), to_bool(*loop->condition),
                     instantiate_body(loop->body, resolve, lazy_accesses)}});
    }
    const auto &end = std::get<LIR::LifetimeEnd>(op.value);
    return add_invocation(
        {SIR::LifetimeEnd{resolve(*end.location), end.if_constructed}});
  }

  template <typename Ops, typename Resolve>
  Vector<SIR::invocation_id>
  instantiate_body(const Ops &ops, const Resolve &resolve,
                   Vector<ResourceId> &lazy_accesses) {
    Vector<SIR::invocation_id> invocations;
    invocations.reserve(ops.size());
    for (const auto &op : ops) {
      invocations.push_back(instantiate(op, resolve, lazy_accesses));
    }
    return invocations;
  }

  SIR::job_id require_job(NodeId node, SIR::entry_id entry) {
    auto &stable_job = m_stable_jobs[*node];
    if (stable_job) {
      return *stable_job;
    }

    SIR::Job job{.index = static_cast<SIR::job_id>(m_sir.jobs.size())};
    const auto resolve = [&](const ast::Location &location) {
      const auto index = location.index();
      const auto period = m_rotation_periods[index];
      const auto resource = require_slot(index, period ? entry % period : 0);
      job.accesses.push_back(resource);
      return resource;
    };
    Vector<ResourceId> lazy_accesses;
    job.invocations = instantiate_body(m_tir.submit.get(node).operations,
                                       resolve, lazy_accesses);
    sort_unique(job.accesses);
    sort_unique(lazy_accesses);

    const auto index = job.index;
    m_sir.jobs.push_back(std::move(job));
    m_lazy_accesses.push_back(std::move(lazy_accesses));
    return index;
  }

  void build_entry(SIR::entry_id index) {
    auto &entry = m_sir.entries.emplace_back(SIR::Entry{.index = index});
    entry.nodes.reserve(m_tir.submit.nodeCount());
    for (std::size_t i = 0; i < m_tir.submit.nodeCount(); ++i) {
      entry.nodes.push_back(add_submit(require_job(NodeId{i}, index)));
    }
  }

  Vector<Users> collect_users(const SIR::Entry &entry) const {
    Vector<Users> users(m_sir.resources.size(), Users{});
    for (const auto slot : entry.nodes) {
      const auto job = *m_sir.submits[slot].job;
      for (const auto resource : m_sir.jobs[job].accesses) {
        users[resource].all.push_back(slot);
      }
      for (const auto resource : m_lazy_accesses[job]) {
        users[resource].lazy.push_back(slot);
      }
    }
    return users;
  }

  void add_dependencies(span<const SlotId> sources, span<const SlotId> targets,
                        Source source) {
    for (const auto target : targets) {
      auto &dependencies = m_sir.submits[target].dependencies;
      for (const auto slot : sources) {
        dependencies.emplace_back(slot, source);
      }
    }
  }

  // Slot IDs for an entry's tasks are consecutive, in task NodeId order.
  Vector<SlotId> frontier(const SIR::Entry &entry, span<const SlotId> users,
                         bool first) const {
    if (users.size() <= 1) {
      return Vector<SlotId>(users);
    }

    const auto base = entry.nodes.front();
    const auto &graph = m_tir.submit;
    BitVector<> reaches_user(graph.nodeCount());
    Vector<SlotId> result;
    const auto lo = users.front() - base;
    const auto hi = users.back() - base;
    std::size_t next = 0;
    for (std::size_t offset = 0; offset <= hi - lo; ++offset) {
      const auto i = first ? lo + offset : hi - offset;
      const auto user = first ? users[next] : users[users.size() - 1 - next];
      const bool uses_resource = user == entry.nodes[i];
      if (uses_resource) {
        ++next;
        if (!reaches_user[i]) {
          result.push_back(user);
        }
      }
      if (uses_resource || reaches_user[i]) {
        const NodeId task{i};
        const auto edges = first ? graph.outgoing(task) : graph.incoming(task);
        for (const auto edge : edges) {
          if (graph.get(edge).kind() == LIR::DependencyKind::SameSubmit) {
            reaches_user.set(*(first ? graph.dst(edge) : graph.src(edge)));
          }
        }
      }
    }
    return result;
  }

  BitVector<> reachable_in_next_submit(std::size_t source) const {
    const auto &graph = m_tir.submit;
    BitVector<> current(graph.nodeCount());
    BitVector<> next(graph.nodeCount());
    current.set(source);

    // Same-submit edges go forward in NodeId order. An inter-submit edge
    // advances to the second copy of the graph.
    for (std::size_t i = source; i < graph.nodeCount(); ++i) {
      if (current[i]) {
        for (const auto edge : graph.outgoing(NodeId{i})) {
          auto &reachable =
              graph.get(edge).kind() == LIR::DependencyKind::SameSubmit
                  ? current
                  : next;
          reachable.set(*graph.dst(edge));
        }
      }
    }
    for (std::size_t i = 0; i < graph.nodeCount(); ++i) {
      if (next[i]) {
        for (const auto edge : graph.outgoing(NodeId{i})) {
          if (graph.get(edge).kind() == LIR::DependencyKind::SameSubmit) {
            next.set(*graph.dst(edge));
          }
        }
      }
    }
    return next;
  }

  void plan_host_rotation(const SIR::Entry &entry) {
    if (entry.nodes.empty()) {
      return;
    }
    // Entry zero uses slot zero for every location, so its physical resource
    // accesses also describe the users of each logical location.
    const auto users = collect_users(entry);
    const auto base = entry.nodes.front();
    const auto &graph = m_tir.submit;
    bool can_share_slots = false;
    if (m_host_pipeline_depth > 1) {
      for (std::size_t i = 0; i < graph.edgeCount(); ++i) {
        if (graph.get(EdgeId{i}).kind() == LIR::DependencyKind::InterSubmit) {
          can_share_slots = true;
          break;
        }
      }
    }

    const auto reuse_needs_dependencies = [&](span<const SlotId> accesses) {
      if (!can_share_slots) {
        return true;
      }
      const auto first = frontier(entry, accesses, true);
      const auto last = frontier(entry, accesses, false);
      return std::ranges::any_of(last, [&](SlotId slot) {
        const auto reachable = reachable_in_next_submit(slot - base);
        return std::ranges::any_of(first, [&](SlotId target) {
          return !reachable[target - base];
        });
      });
    };

    for (const auto &resource : m_sir.resources) {
      const auto location = resource.location.declaration.location->index();
      const auto &accesses = users[resource.index].all;
      if (m_rotation_periods[location] == 0 && can_rotate(resource.location) &&
          !accesses.empty() &&
          reuse_needs_dependencies(accesses)) {
        m_rotation_periods[location] =
            m_device_bindings[location] ? 1 : m_host_pipeline_depth;
      }
    }

    for (const auto slot : entry.nodes) {
      const auto job = *m_sir.submits[slot].job;
      if (std::ranges::none_of(m_sir.jobs[job].accesses, [&](ResourceId resource) {
            const auto &location = m_sir.resources[resource].location;
            return m_rotation_periods[location.declaration.location->index()] > 1;
          })) {
        m_stable_jobs[slot - base] = job;
      }
    }
  }

  void build_submit_dependencies() {
    const auto &graph = m_tir.submit;
    const SIR::Entry *previous = &m_sir.entries.back();
    auto previous_users = collect_users(*previous);
    Vector<ReuseFrontier> reuse(m_sir.resources.size(), ReuseFrontier{});
    for (const auto &entry : m_sir.entries) {
      for (std::size_t i = 0; i < graph.edgeCount(); ++i) {
        const EdgeId edge{i};
        const bool same =
            graph.get(edge).kind() == LIR::DependencyKind::SameSubmit;
        const auto source = (same ? entry : *previous).nodes[*graph.src(edge)];
        const auto target = entry.nodes[*graph.dst(edge)];
        m_sir.submits[target].dependencies.emplace_back(
            source, same ? Source::CurrentSubmit : Source::Stored);
      }

      auto users = collect_users(entry);
      for (const auto &resource : m_sir.resources) {
        const auto &current = users[resource.index];
        const auto &prior = previous_users[resource.index];
        const auto location = resource.location.declaration.location->index();
        if (!current.all.empty() && m_rotation_periods[location] != 0) {
          auto &boundary = reuse[resource.index];
          auto first = frontier(entry, current.all, true);
          if (boundary.last.empty()) {
            boundary.first = std::move(first);
          } else {
            add_dependencies(boundary.last, first, Source::Stored);
          }
          boundary.last = frontier(entry, current.all, false);
        }
        // A lazy constructor can execute on any path that reaches it before
        // its slot is initialized. Its accesses must wait on prior jobs.
        add_dependencies(prior.all, current.lazy, Source::Stored);
        add_dependencies(prior.lazy, current.all, Source::Stored);
      }
      previous = &entry;
      previous_users = std::move(users);
    }
    // Close the cycle from the last use of each slot to its first use.
    for (const auto &boundary : reuse) {
      add_dependencies(boundary.last, boundary.first, Source::Stored);
    }
  }

  SIR::job_id join_job() {
    if (!m_join_job) {
      m_join_job = static_cast<SIR::job_id>(m_sir.jobs.size());
      m_sir.jobs.push_back({.index = *m_join_job});
      m_lazy_accesses.emplace_back();
    }
    return *m_join_job;
  }

  void build_external_dependencies() {
    if (m_sir.externals.empty()) {
      return;
    }
    for (auto &entry : m_sir.entries) {
      const auto users = collect_users(entry);
      for (const auto &external : m_sir.externals) {
        const auto &accesses = users[external.resource].all;
        if (accesses.empty()) {
          continue;
        }
        const auto first = frontier(entry, accesses, true);
        add_dependencies(span<const SlotId>(&external.handle_slot, 1), first,
                         Source::Stored);

        const auto last = frontier(entry, accesses, false);
        auto completion = last.front();
        if (last.size() > 1) {
          completion = add_submit(join_job());
          entry.nodes.push_back(completion);
          add_dependencies(last, span<const SlotId>(&completion, 1),
                           Source::CurrentSubmit);
        }
        m_sir.submits[completion].publish_slots.push_back(external.handle_slot);
      }
    }
  }

  void build_init() {
    Vector<ResourceId> lazy_accesses;
    auto &init = m_sir.init;
    for (const auto &op : m_tir.init.operations) {
      const ast::Location *result = nullptr;
      if (const auto *inst = std::get_if<const ast::Instruction *>(&op.value)) {
        for (const auto &arg : (*inst)->arguments()) {
          if (constructs(arg)) {
            result = arg.location();
            break;
          }
        }
      }
      if (result) {
        require_slot(result->index(), 0);
      }

      // Init constructors can read a canonical slot of each invariant input.
      // Their destination still needs to be constructed in every used slot.
      const auto copies = result ? m_slots[result->index()].size() : 1;
      const auto *buffer =
          result ? m_descriptor_buffers[result->index()] : nullptr;
      for (std::size_t i = 0; i < copies; ++i) {
        const auto resolve = [&](const ast::Location &loc) {
          const auto resource =
              m_slots[loc.index()][(&loc == result || &loc == buffer) ? i : 0];
          init.accesses.push_back(resource);
          return resource;
        };
        init.invocations.push_back(instantiate(op, resolve, lazy_accesses));
      }
    }
    sort_unique(init.accesses);
  }

  void build_shutdown() {
    auto &shutdown = m_sir.shutdown;
    for (const auto &op : m_tir.shutdown.operations) {
      const auto &end = std::get<LIR::LifetimeEnd>(op.value);
      for (const auto resource : m_slots[end.location->index()]) {
        shutdown.invocations.push_back(
            add_invocation({SIR::LifetimeEnd{resource, end.if_constructed}}));
        shutdown.accesses.push_back(resource);
      }
    }
    sort_unique(shutdown.accesses);
  }

  const TIR &m_tir;
  std::uint32_t m_host_pipeline_depth;
  std::uint32_t m_device_pipeline_depth;
  SIR m_sir;
  Vector<Vector<ResourceId>> m_slots;
  // Zero means a single slot with reuse already ordered by other dependencies.
  Vector<std::uint32_t> m_rotation_periods;
  Vector<std::uint32_t> m_device_bindings;
  Vector<const ast::Location *> m_descriptor_buffers;
  Vector<std::optional<SIR::job_id>> m_stable_jobs;
  Vector<Vector<ResourceId>> m_lazy_accesses;
  std::optional<SIR::job_id> m_join_job;
};

} // namespace detail

[[nodiscard]] inline SIR mve(const TIR &tir, const DDIR &ddir, const CDIR &cdir,
                             std::uint32_t host_pipeline_depth,
                             std::uint32_t device_pipeline_depth) {
  ZoneScopedN("flowlog::mve");
  if (host_pipeline_depth == 0 || device_pipeline_depth == 0) {
    throw std::invalid_argument("Flowlog pipeline depths must be positive");
  }
  return detail::ModuleVariableExpansion(tir, host_pipeline_depth,
                                         device_pipeline_depth).build(ddir, cdir);
}

} // namespace strobe::flowlog::compiler
