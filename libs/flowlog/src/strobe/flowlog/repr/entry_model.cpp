#include "strobe/flowlog/repr/entry_model.hpp"
#include "strobe/core/containers/small_vector.hpp"
#include <algorithm>
#include <functional>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>
#include <variant>

namespace strobe::flowlog::repr::compiler {

struct ResourceState {
  entry_id last_access;
  bool retained = false;
  bool construction_planned = false;
  std::optional<slot_id> construction_job{};
  Vector<slot_id> lazy_input_users{};
};

struct SlotReuse {
  resource_id resource;
  entry_id previous_entry;
};

class EntryModelBuilder {
public:
  EntryModelBuilder(uint32_t pipelineDepth,
                    const Graph<OpNode, CarriedLocations> &submit_ops,
                    span<const bool> discarded_at_boundary = {})
      : pipelineDepth(pipelineDepth), init(), shutdown(),
        m_submit_ops(submit_ops),
        m_discarded_at_boundary(discarded_at_boundary) {}
  uint32_t pipelineDepth;

  Vector<Job> jobs;
  Vector<Invocation> invocations;
  Vector<Resource> resources;
  Vector<Entry> entries;
  Vector<External> externals;
  Vector<Submit> submits;
  Job init;
  Job shutdown;

public:
  resource_id requireResource(const intr::MemoryLocation *loc) {
    assert(m_current_entry);
    const entry_id time = m_current_entry->index;
    if (loc->index >= m_loc2res.size()) {
      return addResource(loc, time);
    }
    const span<const resource_id> siblings = m_loc2res[loc->index];
    if (!siblings.empty()) {
      if (requiresStableSlot(loc)) {
        const resource_id resource = siblings.front();
        m_resourceStates[resource].last_access = time;
        return resource;
      }

      const auto [minit, maxit] = std::ranges::minmax_element(
          siblings, {}, [&](const resource_id &index) {
            return m_resourceStates[index].last_access;
          });
      assert(minit != siblings.end());
      assert(maxit != siblings.end());

      const resource_id last = *maxit;
      const entry_id last_access = m_resourceStates[last].last_access;
      if (last_access == time) {
        return last; // Resource already selected for this entry.
      }

      const resource_id oldest = *minit;
      const entry_id oldest_access = m_resourceStates[oldest].last_access;

      assert(oldest_access < time);
      const uint32_t distance = time - oldest_access;
      if (distance >= pipelineDepth) {
        m_slotReuses.push_back(SlotReuse{oldest, oldest_access});
        m_resourceStates[oldest].last_access = time;
        return oldest; // reuse oldest slot.
      }
    }
    return addResource(loc, time);
  }

  void retainResource(resource_id resource) {
    assert(m_current_entry);
    assert(resource < m_resourceStates.size());
    assert(m_resourceStates[resource].last_access == m_current_entry->index);
    m_resourceStates[resource].retained = true;
    m_retainedResources.push_back(resource);
  }

  std::optional<invocation_id> requireInvocation(const OpNode &node) {
    const intr::Operation *op = node.operation;
    span<const intr::OpArgument> op_args = op->arguments;
    SmallVector<InvocationArg> arguments;
    std::optional<resource_id> lazy_result;
    if (node.lazy) {
      // Constructors receive their result slot as the first argument.
      assert(!op_args.empty());
      const auto *location = std::get<intr::MemoryLocation *>(op_args.front());
      const resource_id resource = requireResource(location);
      auto &state = m_resourceStates[resource];
      if (state.construction_planned) {
        return std::nullopt;
      }
      state.construction_planned = true;
      lazy_result = resource;
      arguments.push_back(resource);
      op_args = op_args.subspan(1);
    }

    for (const auto &arg : op_args) {
      if (std::holds_alternative<intr::MemoryLocation *>(arg)) {
        const auto *loc = std::get<intr::MemoryLocation *>(arg);
        const resource_id res = requireResource(loc);
        arguments.push_back(res);
      } else if (std::holds_alternative<Vector<std::byte>>(arg)) {
        const auto &lit = std::get<Vector<std::byte>>(arg);
        arguments.push_back(lit);
      }
    }

    if (op->index >= m_op2invoc.size()) {
      m_op2invoc.resize(op->index + 1);
    }
    const span<const invocation_id> siblings = m_op2invoc[op->index];

    for (const invocation_id sibling : siblings) {
      assert(sibling < invocations.size());
      const Invocation &invoc = invocations[sibling];
      span<const InvocationArg> invoc_args = invoc.arguments;
      assert(invoc_args.size() == arguments.size());
      if (std::ranges::equal(
              invoc_args, arguments,
              [](const InvocationArg &a, const InvocationArg &b) {
                if (a.index() != b.index()) {
                  return false;
                }
                if (const auto *resource = std::get_if<resource_id>(&a)) {
                  return *resource == std::get<resource_id>(b);
                }
                return true;
              })) {
        return sibling;
      }
    }
    const invocation_id id = addInvocation(op, arguments, lazy_result);
    m_op2invoc[op->index].push_back(id);
    return id;
  }

  job_id requireJob(const Task &task) {
    SmallVector<invocation_id, 64> invocation_ids;
    invocation_ids.reserve(task.ops.size());
    for (NodeId id : task.ops) {
      if (const auto invocation = requireInvocation(m_submit_ops.get(id))) {
        invocation_ids.push_back(*invocation);
      }
    }

    for (const Job &job : jobs) {
      if (std::ranges::equal(job.invocations, invocation_ids)) {
        return job.index;
      }
    }

    Job &job = jobs.emplace_back();
    job.index = jobs.size() - 1;
    job.invocations.assign(invocation_ids);
    setJobAccesses(job);
    return job.index;
  }

  entry_id requireEntry(const Graph<Task, CarriedLocations> &tasks) {
    assert(!m_current_entry);
    Entry &entry = m_current_entry.emplace();
    entry.index = static_cast<entry_id>(entries.size());

    for (resource_id resource : m_retainedResources) {
      m_resourceStates[resource].last_access = entry.index;
    }
    m_retainedResources.clear();

    Vector<job_id> job_ids;
    job_ids.reserve(tasks.nodeCount());
    for (size_t t = 0; t < tasks.nodeCount(); ++t) {
      job_ids.push_back(requireJob(tasks.get(NodeId{t})));
    }

    const auto job_for_slot = [&](slot_id slot) { return *submits[slot].job; };
    for (const Entry &existing : entries) {
      if (std::ranges::equal(existing.nodes, job_ids, {}, job_for_slot)) {
        addReuseDependencies(existing);
        m_current_entry.reset();
        return existing.index;
      }
    }

    const Entry *previous = entries.empty() ? nullptr : &entries.back();
    const auto first_job_slot = static_cast<slot_id>(submits.size());
    entry.nodes.reserve(job_ids.size());
    for (size_t t = 0; t < job_ids.size(); ++t) {
      const NodeId task{t};
      const auto slot = static_cast<slot_id>(submits.size());
      submits.emplace_back();
      submits[slot].job = job_ids[t];
      submits[slot].publish_slots.push_back(slot);
      addConstructionDependencies(slot, first_job_slot, jobs[job_ids[t]]);
      for (EdgeId edge : tasks.incoming(task)) {
        const auto &carried = tasks.get(edge);
        const auto source = *tasks.src(edge);
        if (carried.empty()) {
          submits[slot].dependencies.emplace_back(
              entry.nodes[source], DependencySource::CurrentSubmit);
          continue;
        }

        if (previous) {
          submits[slot].dependencies.emplace_back(
              previous->nodes[source], DependencySource::Stored);
        }
        for (const auto *location : carried) {
          retainResource(requireResource(location));
        }
      }
      entry.nodes.push_back(slot);
    }

    addReuseDependencies(entry);
    const entry_id index = entry.index;
    entries.push_back(std::move(entry));
    m_current_entry.reset();
    return index;
  }

  void buildInit(const Task &task, const Graph<OpNode> &ops) {
    if (task.ops.empty()) {
      return;
    }

    Vector<std::optional<resource_id>> initialized(m_loc2res.size());
    for (NodeId id : task.ops) {
      const auto *op = ops.get(id).operation;
      span<const intr::OpArgument> inputs = op->arguments;
      SmallVector<InvocationArg> arguments;
      if (op->returns) {
        // The constructor ABI puts the result before its inputs.
        assert(!inputs.empty() &&
               std::get<intr::MemoryLocation *>(inputs.front()) == op->returns);
        arguments.emplace_back(resource_id{});
        inputs = inputs.subspan(1);
      }

      for (const auto &input : inputs) {
        if (const auto *location = std::get_if<intr::MemoryLocation *>(&input)) {
          const size_t index = (*location)->index;
          if (index >= initialized.size() || !initialized[index]) {
            throw std::logic_error(
                "Flowlog init uses a location before its construction");
          }
          arguments.push_back(*initialized[index]);
        } else {
          arguments.push_back(std::get<Vector<std::byte>>(input));
        }
      }

      if (const auto *result = op->returns) {
        const size_t index = result->index;
        if (index >= m_loc2res.size() || m_loc2res[index].empty()) {
          addResource(result, -1);
        }
        const auto &slots = m_loc2res[index];
        for (resource_id resource : slots) {
          arguments.front() = resource;
          init.invocations.push_back(addInvocation(op, arguments));
        }
        if (index >= initialized.size()) {
          initialized.resize(index + 1);
        }
        initialized[index] = slots.front();
      } else {
        init.invocations.push_back(addInvocation(op, arguments));
      }
    }
    setJobAccesses(init);
  }

  void buildShutdown(const Task &task, const Graph<OpNode> &ops) {
    // Finalizers are recorded in declaration order. Tear down later statics
    // first so objects constructed from earlier statics can release them.
    for (size_t i = task.ops.size(); i > 0; --i) {
      const auto *op = ops.get(task.ops[i - 1]).operation;
      assert(op->arguments.size() == 1);
      const auto *location =
          std::get<intr::MemoryLocation *>(op->arguments.front());
      if (location->index >= m_loc2res.size()) {
        continue;
      }

      for (resource_id resource : m_loc2res[location->index]) {
        const InvocationArg arguments[] = {resource};
        const invocation_id invocation = addInvocation(op, arguments);
        invocations[invocation].construction_guard =
            m_resourceStates[resource].construction_job;
        shutdown.invocations.push_back(invocation);
      }
    }
    setJobAccesses(shutdown);
  }

  EntryModel finalize(const TaskModel &model, entry_id cycle_start) noexcept {
    const auto &tasks = model.submit;
    const Entry &last = entries.back();
    const Entry &next = entries[cycle_start];
    for (size_t i = 0; i < tasks.edgeCount(); ++i) {
      const EdgeId edge{i};
      if (tasks.get(edge).empty()) {
        continue;
      }

      const NodeId source = tasks.src(edge);
      const NodeId target = tasks.dst(edge);
      submits[next.nodes[*target]].dependencies.emplace_back(
          last.nodes[*source], DependencySource::Stored);
    }

    addCycleReuseDependencies(cycle_start);
    addDiscardedConflictDependencies(model, cycle_start);
    addExternalDependencies();
    for (Submit &submit : submits) {
      auto &dependencies = submit.dependencies;
      std::ranges::sort(dependencies);
      const auto duplicates = std::ranges::unique(dependencies);
      dependencies.resize(dependencies.size() - duplicates.size());
    }

    return EntryModel{
        .resources = std::move(resources),
        .invocations = std::move(invocations),
        .jobs = std::move(jobs),
        .init = std::move(init),
        .shutdown = std::move(shutdown),
        .entries = std::move(entries),
        .cycle_start = cycle_start,
        .externals = std::move(externals),
        .submits = std::move(submits),
    };
  }

private:
  bool requiresStableSlot(const intr::MemoryLocation *loc) const noexcept {
    const bool discarded = loc->index < m_discarded_at_boundary.size() &&
                           m_discarded_at_boundary[loc->index];
    return loc->external || (loc->storage == intr::Storage::Static && !discarded);
  }

  resource_id addResource(const intr::MemoryLocation *loc, entry_id last_access) {
    if (loc->index >= m_loc2res.size()) {
      m_loc2res.resize(loc->index + 1);
    }
    const resource_id index = resources.size();
    resources.push_back(Resource{.index = index, .location = loc});
    m_resourceStates.push_back(ResourceState{
        .last_access = last_access, .retained = requiresStableSlot(loc)});
    m_loc2res[loc->index].push_back(index);
    if (loc->external) {
      const auto slot = static_cast<slot_id>(submits.size());
      submits.emplace_back();
      externals.push_back(External{.name = loc->name,
                                   .resource = index,
                                   .handle_slot = slot});
    }
    return index;
  }

  invocation_id addInvocation(const intr::Operation *op,
                              span<const InvocationArg> arguments,
                              std::optional<resource_id> lazy_result = {}) {
    Invocation &invoc = invocations.emplace_back();
    invoc.index = invocations.size() - 1;
    invoc.operation = op;
    invoc.arguments.assign(arguments);
    invoc.lazy_result = lazy_result;
    return invoc.index;
  }

  void setJobAccesses(Job &job) const {
    for (invocation_id id : job.invocations) {
      for (const InvocationArg &argument : invocations[id].arguments) {
        if (const auto *resource = std::get_if<resource_id>(&argument)) {
          job.accesses.push_back(*resource);
        }
      }
    }
    std::ranges::sort(job.accesses);
    const auto duplicates = std::ranges::unique(job.accesses);
    job.accesses.resize(job.accesses.size() - duplicates.size());
  }

  const Job &jobBody(slot_id slot) const {
    return jobs[*submits[slot].job];
  }

  void addDiscardedConflictDependencies(const TaskModel &model,
                                        entry_id cycle_start) {
    const auto &conflicts = model.op_model.discarded_conflicts;
    if (conflicts.empty()) {
      return;
    }

    Vector<size_t> task_of_op(m_submit_ops.nodeCount());
    for (size_t i = 0; i < model.submit.nodeCount(); ++i) {
      for (NodeId op : model.submit.get(NodeId{i}).ops) {
        task_of_op[*op] = i;
      }
    }

    for (const auto &[source, target, location] : conflicts) {
      // Rotating slots and external storage have their own reuse dependencies.
      if (location->external || !requiresStableSlot(location)) {
        continue;
      }
      for (size_t i = 0; i < entries.size(); ++i) {
        const Entry &previous = entries[i];
        const Entry &next =
            i + 1 < entries.size() ? entries[i + 1] : entries[cycle_start];
        const slot_id predecessor = previous.nodes[task_of_op[*source]];
        const slot_id successor = next.nodes[task_of_op[*target]];
        submits[successor].dependencies.emplace_back(predecessor,
                                                     DependencySource::Stored);
      }
    }
  }

  void addExternalDependencies() {
    if (externals.empty()) {
      return;
    }

    constexpr size_t no_external = std::numeric_limits<size_t>::max();
    Vector<size_t> external_indices(resources.size(), no_external);
    for (size_t i = 0; i < externals.size(); ++i) {
      external_indices[externals[i].resource] = i;
    }
    for (const Entry &entry : entries) {
      Vector<std::optional<slot_id>> last_access(externals.size());
      for (slot_id slot : entry.nodes) {
        for (resource_id resource : jobBody(slot).accesses) {
          const size_t index = external_indices[resource];
          if (index == no_external) {
            continue;
          }
          if (!last_access[index]) {
            submits[slot].dependencies.emplace_back(
                externals[index].handle_slot, DependencySource::Stored);
          }
          last_access[index] = slot;
        }
      }
      for (size_t i = 0; i < externals.size(); ++i) {
        if (last_access[i]) {
          submits[*last_access[i]].publish_slots.push_back(
              externals[i].handle_slot);
        }
      }
    }
  }

  void addConstructionDependencies(slot_id slot, slot_id first_job_slot,
                                   const Job &body) {
    for (invocation_id id : body.invocations) {
      const Invocation &invocation = invocations[id];
      if (const auto resource = invocation.lazy_result) {
        m_resourceStates[*resource].construction_job = slot;
        addLazyInputDependencies(slot, invocation);
      }
    }
    for (resource_id resource : body.accesses) {
      const auto &state = m_resourceStates[resource];
      const auto constructor = state.construction_job;
      if (constructor && *constructor != slot) {
        const auto source = *constructor < first_job_slot
                                ? DependencySource::Stored
                                : DependencySource::CurrentSubmit;
        submits[slot].dependencies.emplace_back(*constructor, source);
      }
      // Initializers disappear from later entries. Keep their earlier accesses
      // to shared inputs ordered even when no constructor remains in this entry.
      for (const auto initializer : state.lazy_input_users) {
        if (initializer >= first_job_slot) {
          break;
        }
        submits[slot].dependencies.emplace_back(initializer,
                                                 DependencySource::Stored);
      }
    }
  }

  void addLazyInputDependencies(slot_id slot, const Invocation &invocation) {
    const auto inputs = span<const InvocationArg>{invocation.arguments}.subspan(1);
    for (const auto &input : inputs) {
      if (const auto *resource = std::get_if<resource_id>(&input)) {
        auto &users = m_resourceStates[*resource].lazy_input_users;
        if (users.empty() || users.back() != slot) {
          users.push_back(slot);
        }
      }
    }
    for (const Entry &previous : entries) {
      for (slot_id source : previous.nodes) {
        const auto &accesses = jobBody(source).accesses;
        if (std::ranges::any_of(inputs, [&](const InvocationArg &argument) {
              const auto *resource = std::get_if<resource_id>(&argument);
              return resource && std::ranges::binary_search(accesses, *resource);
            })) {
          submits[slot].dependencies.emplace_back(source,
                                                  DependencySource::Stored);
        }
      }
    }
  }

  void addReuseDependencies(const Entry &previous, const Entry &next,
                            resource_id resource) {
    SmallVector<slot_id> targets;
    for (slot_id slot : next.nodes) {
      if (std::ranges::binary_search(jobBody(slot).accesses, resource)) {
        targets.push_back(slot);
      }
    }
    for (slot_id slot : previous.nodes) {
      if (std::ranges::binary_search(jobBody(slot).accesses, resource)) {
        for (slot_id target : targets) {
          submits[target].dependencies.emplace_back(slot,
                                                    DependencySource::Stored);
        }
      }
    }
  }

  void addReuseDependencies(const Entry &entry) {
    for (const auto &[resource, previous] : m_slotReuses) {
      addReuseDependencies(entries[previous], entry, resource);
    }
    m_slotReuses.clear();
  }

  void addCycleReuseDependencies(entry_id cycle_start) {
    struct ResourceUses {
      entry_id first = -1;
      entry_id last = -1;
    };

    // Slots first used later in the cycle are recycled after its entry point.
    Vector<ResourceUses> uses(resources.size());
    for (size_t i = static_cast<size_t>(cycle_start); i < entries.size(); ++i) {
      const Entry &entry = entries[i];
      for (slot_id slot : entry.nodes) {
        for (resource_id resource : jobBody(slot).accesses) {
          if (m_resourceStates[resource].retained) {
            continue;
          }
          auto &use = uses[resource];
          if (use.first == -1) {
            use.first = entry.index;
          }
          use.last = entry.index;
        }
      }
    }
    for (resource_id resource = 0; resource < uses.size(); ++resource) {
      const auto &[first, last] = uses[resource];
      if (first != -1) {
        addReuseDependencies(entries[last], entries[first], resource);
      }
    }
  }

  const Graph<OpNode, CarriedLocations> &m_submit_ops;
  span<const bool> m_discarded_at_boundary;
  std::optional<Entry> m_current_entry;
  Vector<resource_id> m_retainedResources;
  Vector<ResourceState> m_resourceStates;
  Vector<SlotReuse> m_slotReuses;
  Vector<Vector<resource_id>> m_loc2res;

  Vector<Vector<invocation_id>> m_op2invoc;
};

EntryModel build_entry_model(TaskModel &model, uint32_t pipeline_depth) {
  EntryModelBuilder builder{pipeline_depth, model.op_model.submit,
                            model.op_model.discarded_at_boundary};

  while (true) {
    const size_t entry_count = builder.entries.size();
    const entry_id index = builder.requireEntry(model.submit);
    if (builder.entries.size() == entry_count) {
      builder.buildInit(model.init, model.op_model.init);
      builder.buildShutdown(model.shutdown, model.op_model.shutdown);
      return builder.finalize(model, index);
    }
  }
}
} // namespace strobe::flowlog::repr::compiler
