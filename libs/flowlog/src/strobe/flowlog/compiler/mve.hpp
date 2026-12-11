#pragma once

#include "strobe/core/containers/bitvec.hpp"
#include "strobe/flowlog/compiler/sir.hpp"
#include "strobe/flowlog/compiler/tir.hpp"
#include <algorithm>
#include <cstddef>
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

public:
  ModuleVariableExpansion(const TIR &tir, std::uint32_t pipeline_depth)
      : m_tir(tir), m_pipeline_depth(pipeline_depth),
        m_slots(tir.locations.size(), Vector<ResourceId>{}),
        m_rotating_locations(tir.locations.size()),
        m_stable_jobs(tir.submit.nodeCount(), std::nullopt) {}

  SIR build() {
    build_externals();
    build_entry(0);
    plan_rotation(m_sir.entries.front());
    if (m_rotating_locations.any()) {
      for (SIR::entry_id i = 1; i < m_pipeline_depth; ++i) {
        build_entry(i);
      }
    }
    build_submit_dependencies();
    build_external_dependencies();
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
      const auto resource =
          require_slot(index, m_rotating_locations[index] ? entry : 0);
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

  void plan_rotation(const SIR::Entry &entry) {
    if (entry.nodes.empty()) {
      return;
    }
    // Entry zero uses slot zero for every location, so its physical resource
    // accesses also describe the users of each logical location.
    const auto users = collect_users(entry);
    const auto base = entry.nodes.front();
    const auto &graph = m_tir.submit;
    bool can_share_slots = false;
    if (m_pipeline_depth > 1) {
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
      const auto &accesses = users[resource.index].all;
      if (can_rotate(resource.location) && !accesses.empty() &&
          reuse_needs_dependencies(accesses)) {
        const auto location = resource.location.declaration.location->index();
        m_rotating_locations.set(location);
      }
    }

    for (const auto slot : entry.nodes) {
      const auto job = *m_sir.submits[slot].job;
      if (std::ranges::none_of(m_sir.jobs[job].accesses, [&](ResourceId resource) {
            const auto &location = m_sir.resources[resource].location;
            return m_rotating_locations[location.declaration.location->index()];
          })) {
        m_stable_jobs[slot - base] = job;
      }
    }
  }

  void build_submit_dependencies() {
    const auto &graph = m_tir.submit;
    const SIR::Entry *previous = &m_sir.entries.back();
    auto previous_users = collect_users(*previous);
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
        if (!current.all.empty() && m_rotating_locations[location]) {
          // A rotating resource next appears when this entry is reused.
          add_dependencies(frontier(entry, current.all, false),
                           frontier(entry, current.all, true), Source::Stored);
        }
        // A lazy constructor can execute on any path that reaches it before
        // its slot is initialized. Its accesses must wait on prior jobs.
        add_dependencies(prior.all, current.lazy, Source::Stored);
        add_dependencies(prior.lazy, current.all, Source::Stored);
      }
      previous = &entry;
      previous_users = std::move(users);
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
      for (std::size_t i = 0; i < copies; ++i) {
        const auto resolve = [&](const ast::Location &loc) {
          const auto resource = m_slots[loc.index()][&loc == result ? i : 0];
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
  std::uint32_t m_pipeline_depth;
  SIR m_sir;
  Vector<Vector<ResourceId>> m_slots;
  BitVector<> m_rotating_locations;
  Vector<std::optional<SIR::job_id>> m_stable_jobs;
  Vector<Vector<ResourceId>> m_lazy_accesses;
  std::optional<SIR::job_id> m_join_job;
};

} // namespace detail

[[nodiscard]] inline SIR mve(const TIR &tir, std::uint32_t pipeline_depth = 2) {
  ZoneScopedN("flowlog::mve");
  if (pipeline_depth == 0) {
    throw std::invalid_argument("Flowlog pipeline depth must be positive");
  }
  return detail::ModuleVariableExpansion(tir, pipeline_depth).build();
}

} // namespace strobe::flowlog::compiler
