#include "strobe/flowlog/intr/intr.hpp"
#include "strobe/core/containers/bitvec.hpp"
#include "strobe/core/containers/vector.hpp"
#include "strobe/core/graph/algorithms/topological_sort.hpp"
#include "strobe/core/graph/graph_builder.hpp"
#include "strobe/core/memory/align.hpp"
#include "strobe/core/memory/box.hpp"
#include "strobe/core/sync/allocator.hpp"
#include "strobe/core/sync/job_id.hpp"
#include "strobe/core/sync/job_scheduler.hpp"
#include "strobe/flowlog/abi.hpp"
#include "strobe/flowlog/intr/operation.hpp"
#include "strobe/jit//module.hpp"
#include "strobe/jit/jit.hpp"
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <stdexcept>
#include <tracy/Tracy.hpp>

namespace strobe::flowlog::intr {

static Box<Context> m_context;

void begin_ctx() { m_context = make_box<Context, Mallocator>({}); }

Context *ctx() noexcept {
  assert(m_context);
  return m_context.get();
}

Operation *emit_op(jit::FnCapture fn) noexcept { return ctx()->emit_op(fn); }

Operation *emit_noop() noexcept { return ctx()->emit_noop(); }

void reads_memory(Operation *op, MemoryLocation *loc) noexcept {
  ctx()->reads_memory(op, loc);
}
void writes_memory(Operation *op, MemoryLocation *loc) noexcept {
  ctx()->writes_memory(op, loc);
}
void modifies_memory(Operation *op, MemoryLocation *loc) noexcept {
  ctx()->modifies_memory(op, loc);
}

[[nodiscard]] MemoryLocation *make_memory(size_t size, size_t align,
                                          std::string_view name) noexcept {
  return ctx()->model.let<MemoryLocation>(ctx()->memory_index++, size, align,
                                          name);
}

void task_fork(bool weak) noexcept { ctx()->task_fork(weak); }

MemoryLocation *make_const_memory(span<const std::byte> data, size_t align) {
  auto *context = ctx();
  MemoryLocation *loc = make_memory(data.size(), align);
  Constant *constant = context->model.let<Constant>(data);
  context->const_initalized(loc, constant) |= true;
  return loc;
}

static void record_destructors(span<MemoryLocation *const> locations) {
  for (const auto &loc : locations) {
    intr::task_fork(true);
    Operation *op;
    if (!loc->external && loc->destructor.has_value()) {
      op = emit_op(loc->destructor.value());
    } else {
      op = emit_noop();
    }
    op->tag = OperationTag::LifetimeEnd;
    loc->end = op;
    op->arguments.push_back(loc);
    modifies_memory(op, loc);
  }
}

static Graph<Task *> build_task_graph() {
  auto *context = ctx();
  Model *model = &context->model;
  // ### Task Graph
  GraphBuilder<Task *> taskGraph;
  model->given([&](Any<Task> t1) noexcept {
    Vector<NodeId> nodes;
    for (const auto &m : *context->task(t1)) {
      nodes.push_back(taskGraph.addNode(m[t1]));
    }
    for (const NodeId node : nodes) {
      Task *task = taskGraph.get(node);
      for (const auto &m : *context->task_dependency(task, t1)) {
        Task *dependency = m[t1];
        for (const NodeId dst : nodes) {
          if (taskGraph.get(dst) == dependency) {
            taskGraph.addEdge(node, dst);
            break;
          }
        }
      }
    }
  });
  return taskGraph.finish();
}

struct Invocation {
  Vector<size_t> arguments; // indexes allocation.offsets
  std::optional<jit::FnCapture> fn;
  std::string name;
};

struct JobInfo {
  Vector<Invocation> invocations;
  Vector<size_t> dependencies;
};

static Graph<Operation *> build_op_graph(span<Operation *> ops) {
  auto *context = ctx();
  GraphBuilder<Operation *> graph;
  for (Operation *op : ops) {
    graph.addNode(op);
  }

  for (size_t source = 0; source < ops.size(); ++source) {
    for (size_t target = 0; target < ops.size(); ++target) {
      if (*context->op_happens_before(ops[source], ops[target])) {
        graph.addEdge(NodeId{source}, NodeId{target});
      }
    }
  }
  return graph.finish();
}

static Vector<Operation *> linearize_ops(const Graph<Operation *> &graph) {
  // reverse kahan topological sort, with memory usage tie breaker.
  // traversing from the back the sort preferrs seen locations, as
  // this moves last usages of a resource later in the reverse order
  // (i.e. earlier in the forward order => eager destruction)
  auto *context = ctx();
  BitVector seen_loc(context->memory_index);
  Vector<uint32_t> remaining_successors(graph.nodeCount());
  Vector<NodeId> ready;
  Vector<Operation *> order;
  order.reserve(graph.nodeCount());

  for (uint32_t i = 0; i < graph.nodeCount(); ++i) {
    NodeId node{i};
    remaining_successors[i] = graph.outdeg(node);
    if (remaining_successors[i] == 0) {
      ready.push_back(node);
    }
  }

  const auto touches_seen_location = [&](const Operation *op) {
    return std::ranges::any_of(op->arguments, [&](const MemoryLocation *loc) {
      return seen_loc.test(loc->index);
    });
  };

  while (!ready.empty()) {
    auto next = std::ranges::max_element(ready, [&](NodeId lhs, NodeId rhs) {
      Operation *left = graph.get(lhs);
      Operation *right = graph.get(rhs);
      const bool left_seen = touches_seen_location(left);
      const bool right_seen = touches_seen_location(right);
      if (left_seen != right_seen) {
        return right_seen;
      }
      return *context->op_program_order(left, right);
    });
    const NodeId node = *next;
    *next = ready.back();
    ready.pop_back();

    Operation *op = graph.get(node);
    order.push_back(op);
    for (const MemoryLocation *loc : op->arguments) {
      seen_loc.set(loc->index);
    }

    for (EdgeId edge : graph.incoming(node)) {
      const NodeId predecessor = graph.src(edge);
      if (--remaining_successors[*predecessor] == 0) {
        ready.push_back(predecessor);
      }
    }
  }

  assert(order.size() == graph.nodeCount());
  std::ranges::reverse(order);
  return order;
}

static Vector<JobInfo> linearize_jobs(Graph<Task *> graph) {
  auto *context = ctx();
  Model *model = &context->model;

  Vector<NodeId> order = graph::topological_sort(graph);

  Vector<JobInfo> jobs;
  jobs.reserve(graph.nodeCount());

  for (NodeId nid : order) {
    Task *task = graph.get(nid);
    auto &job = jobs.emplace_back();
    job.dependencies.reserve(graph.indeg(nid));
    for (EdgeId eid : graph.incoming(nid)) {
      NodeId src = graph.src(eid);
      size_t index =
          std::distance(order.begin(), std::ranges::find(order, src));
      job.dependencies.push_back(index);
    }

    const size_t job_index = jobs.size() - 1;
    model->given([&](Any<Task> predecessor) {
      for (const auto &match :
           *context->inter_submit_dependency(predecessor, task)) {
        Task *previous_task = match[predecessor];
        const auto previous_node = std::ranges::find_if(
            order, [&](NodeId id) { return graph.get(id) == previous_task; });
        const size_t previous_index =
            std::distance(order.begin(), previous_node);
        // Reduced cross-submit edges can use slots that still hold old handles.
        if (previous_node == order.end() || previous_index < job_index) {
          throw std::logic_error(
              "Flowlog cannot reuse the previous job handle");
        }
        job.dependencies.push_back(previous_index);
      }
    });

    Vector<Operation *> ops;
    model->given([&](Any<Operation> op) noexcept {
      for (const auto &m : *context->task_contains(task, op)) {
        ops.push_back(m[op]);
      }
    });

    Graph<Operation *> graph = build_op_graph(ops);
    Vector<Operation *> linearized_ops = linearize_ops(graph);

    job.invocations.reserve(linearized_ops.size());
    for (uint32_t i = 0; i < linearized_ops.size(); ++i) {
      const auto &op = linearized_ops[i];
      Vector<size_t> arguments;
      for (MemoryLocation *loc : op->arguments) {
        arguments.push_back(loc->index);
      }
      job.invocations.push_back(Invocation{
          .arguments = std::move(arguments),
          .fn = op->fn,
          .name = op->name,
      });
    }
  }
  return jobs;
}

struct BssLayout {
  size_t size;
  size_t align;
  Vector<size_t> offsets;
};

static BssLayout plan_memory_layout(span<MemoryLocation *const> locations,
                                    span<const JobInfo> jobs) {
  // ### Memory Planning
  BssLayout bss;
  { // host-memory-layout
    assert(locations.size() == ctx()->memory_index);
    bss.offsets.resize(locations.size());
    size_t maxAlign = alignof(JobHandle);
    size_t offset = sizeof(JobHandle) * jobs.size();
    // NOTE: simplest possible plan.
    for (uint32_t i = 0; i < locations.size(); ++i) {
      const auto *loc = locations[i];
      maxAlign = std::max(maxAlign, loc->align);

      offset = memory::align_up(offset, loc->align);
      bss.offsets[loc->index] = offset;
      offset += loc->size;
    }
    offset = memory::align_up(offset, maxAlign);
    bss.size = offset;
    bss.align = maxAlign;
  }
  return bss;
}

struct TryBindCall {
  const BindInfo *info;
  const char *name;
  void *destination;
  bool matched;
};

struct AcquireCall {
  SubmitInfo *runtime;
  JobHandle result;
};

struct AddDependencyCall {
  SubmitInfo *runtime;
  JobHandle *job;
  JobHandle *dependency;
};

struct SubmitCall {
  SubmitInfo *runtime;
  JobHandle *job;
  JobEntry entry;
};

struct Buildins {
  jit::FnCapture try_bind;
  jit::FnCapture acquire;
  jit::FnCapture addDependency;
  jit::FnCapture submit;
};

static Buildins capture_buildins() {
  auto try_bind = jit::capture([](void *argument) noexcept {
    auto &call = *static_cast<TryBindCall *>(argument);
    if (!call.matched && std::strcmp(call.info->name, call.name) == 0) {
      std::memcpy(call.destination, call.info->ptr, call.info->size);
      call.matched = true;
    }
  });
  jit::FnCapture acquire = jit::capture([](void *argument) noexcept {
    auto *call = static_cast<AcquireCall *>(argument);
    call->result = call->runtime->acquire(call->runtime->scheduler);
  });

  jit::FnCapture addDependency = jit::capture([](void *argument) noexcept {
    auto *call = static_cast<AddDependencyCall *>(argument);
    const JobHandle dependency = *call->dependency;
    if (dependency != no_job) {
      call->runtime->add_dependency(call->runtime->scheduler, *call->job,
                                    dependency);
    }
  });

  jit::FnCapture submit = jit::capture([](void *argument) noexcept {
    auto *call = static_cast<SubmitCall *>(argument);
    call->runtime->submit(call->runtime->scheduler, *call->job, call->entry,
                          nullptr);
  });
  return Buildins{
      .try_bind = try_bind,
      .acquire = acquire,
      .addDependency = addDependency,
      .submit = submit,
  };
}

static void def_init(jit::Module &m, BssLayout &layout, jit::Pointer bss,
                     size_t job_count) {
  auto *context = ctx();
  Model *model = &context->model;
  jit::Function init =
      m.def("init", jit::Linkage::Internal,
            [&](jit::BodyBuilder &body, jit::Pointer) noexcept {
              for (size_t j = 0; j < job_count; ++j) {
                body.store(bss + j * sizeof(JobHandle), no_job);
              }
              model->given([&](Any<MemoryLocation> loc, Any<Constant> c) {
                for (const auto &m : *context->const_initalized(loc, c)) {
                  MemoryLocation *location = m[loc];
                  Constant *constant = m[c];
                  size_t offset = layout.offsets[location->index];
                  assert(location->size == constant->data.size());

                  // body.copy(storage + offset)
                  body.store(bss + offset, constant->data.data(),
                             location->size, location->align);
                }
              });
            });
  m.on_load(init);
}

static void def_bind(jit::Module &m, const BssLayout &layout, jit::Pointer bss,
                     span<MemoryLocation *const> locations,
                     const Buildins &buildins) {
  Vector<const MemoryLocation *> externals;
  for (const MemoryLocation *loc : locations) {
    if (loc->external) {
      externals.push_back(loc);
    }
  }

  m.def("bind", jit::Linkage::External,
        [&](jit::BodyBuilder &body, jit::Pointer arg) noexcept {
          jit::Pointer call =
              body.alloca(sizeof(TryBindCall), alignof(TryBindCall));
          body.store(call + offsetof(TryBindCall, info), arg);
          body.store(call + offsetof(TryBindCall, matched), false);

          for (const MemoryLocation *loc : externals) {
            jit::Pointer name = m.constant(loc->name.c_str(),
                                           loc->name.size() + 1, alignof(char));
            body.store(call + offsetof(TryBindCall, name), name);
            body.store(call + offsetof(TryBindCall, destination),
                       bss + layout.offsets[loc->index]);
            body.call(buildins.try_bind, call);
          }
        });
}

static Vector<jit::Function> def_job_fns(jit::Module &m,
                                         const BssLayout &layout,
                                         jit::Pointer bss,
                                         span<const JobInfo> jobs) {
  Vector<jit::Function> jobFns(jobs.size());
  for (size_t j = 0; j < jobs.size(); ++j) {
    const auto &job = jobs[j];
    jobFns[j] =
        m.def(fmt::format("job_{}", j), jit::Linkage::Internal,
              [&](jit::BodyBuilder &body, jit::Pointer) noexcept {
                for (const Invocation &invoc : job.invocations) {
                  if (!invoc.fn.has_value()) {
                    continue; // noop.
                  }

                  jit::Pointer argv = body.alloca(
                      sizeof(void *) * invoc.arguments.size(), alignof(void *));
                  for (size_t i = 0; i < invoc.arguments.size(); ++i) {
                    const size_t memoryIndex = invoc.arguments[i];
                    const size_t offset = layout.offsets[memoryIndex];
                    body.store(argv + i * sizeof(void *), bss + offset);
                  }
                  body.call(invoc.fn.value(), argv);
                }
              });
  }
  return jobFns;
}

static void def_submit(jit::Module &m, const BssLayout &layout,
                       jit::Pointer bss, span<const JobInfo> jobs,
                       const Buildins &buildins) {
  Vector<jit::Function> jobFns = def_job_fns(m, layout, bss, jobs);
  m.def("submit", jit::Linkage::External,
        [&](jit::BodyBuilder &body, jit::Pointer abi) {
          jit::Pointer acquireAbi =
              body.alloca(sizeof(AcquireCall), alignof(AcquireCall));
          body.store(acquireAbi + offsetof(AcquireCall, runtime), abi);
          const jit::Pointer current_job =
              acquireAbi + offsetof(AcquireCall, result);

          jit::Pointer addDependencyAbi = body.alloca(
              sizeof(AddDependencyCall), alignof(AddDependencyCall));
          body.store(addDependencyAbi + offsetof(AddDependencyCall, runtime),
                     abi);
          body.store(addDependencyAbi + offsetof(AddDependencyCall, job),
                     current_job);

          for (size_t j = 0; j < jobs.size(); ++j) {
            const auto &job = jobs[j];
            body.call(buildins.acquire, acquireAbi);

            // Earlier slots hold current handles. This slot and later slots
            // still hold previous handles.
            for (const size_t dep : job.dependencies) {
              body.store(addDependencyAbi +
                             offsetof(AddDependencyCall, dependency),
                         bss + dep * sizeof(JobHandle));
              body.call(buildins.addDependency, addDependencyAbi);
            }

            // A previous dependency may read this job's own slot.
            const jit::Pointer job_slot = bss + j * sizeof(JobHandle);
            body.copy<JobHandle>(job_slot, current_job);

            jit::Pointer submitAbi =
                body.alloca(sizeof(SubmitCall), alignof(SubmitCall));
            body.store(submitAbi + offsetof(SubmitCall, runtime), abi);
            body.store(submitAbi + offsetof(SubmitCall, job), job_slot);
            body.store(submitAbi + offsetof(SubmitCall, entry), jobFns[j]);
            body.call(buildins.submit, submitAbi);
          }
        });
}

jit::Dylib end_ctx() {

  auto *context = ctx();
  Model *model = &context->model;
  auto locations = model->all_of<MemoryLocation>();

  record_destructors(locations); // modifies model.

  Graph graph = build_task_graph();
  Vector<JobInfo> jobs = linearize_jobs(graph);
  BssLayout layout = plan_memory_layout(locations, jobs);

  // ### tmp sync runtime.

  Buildins buildins = capture_buildins();

  jit::Module m;
  jit::Pointer bss = m.storage(layout.size, layout.align);
  def_init(m, layout, bss, jobs.size());
  def_bind(m, layout, bss, locations, buildins);
  def_submit(m, layout, bss, jobs, buildins);

  jit::Dylib dylib = m.compile();
  assert(!dylib.bytes().empty());
  return dylib;
}

} // namespace strobe::flowlog::intr
