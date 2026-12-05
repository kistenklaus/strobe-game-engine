#include "strobe/flowlog/intr/intr.hpp"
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
#include <chrono>
#include <cstddef>
#include <cstring>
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
    if (loc->external) {
      continue;
    }
    intr::task_fork(true);
    Operation *op;
    if (loc->destructor.has_value()) {
      op = emit_op(loc->destructor.value());
    } else {
      op = emit_noop();
    }
    op->arguments.push_back(loc);
    modifies_memory(op, loc);
  }
}

jit::Dylib end_ctx() {

  auto *context = ctx();
  Model *model = &context->model;

  auto locations = model->all_of<MemoryLocation>();

  record_destructors(locations);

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
  Graph graph = taskGraph.finish();
  Vector<NodeId> order = graph::topological_sort(graph);

  struct Invocation {
    Vector<size_t> arguments; // indexes allocation.offsets
    std::optional<jit::FnCapture> fn;
    std::string name;
  };

  struct JobInfo {
    Vector<Invocation> invocations;
    Vector<size_t> dependencies;
  };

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
    Vector<Operation *> ops;
    model->given([&](Any<Operation> op) noexcept {
      for (const auto &m : *context->task_contains(task, op)) {
        ops.push_back(m[op]);
      }
    });
    std::ranges::sort(ops, [&](Operation *lhs, Operation *rhs) -> bool {
      return *context->op_program_order(lhs, rhs);
    });

    job.invocations.reserve(ops.size());
    for (uint32_t i = 0; i < ops.size(); ++i) {

      Vector<size_t> arguments;
      for (MemoryLocation *loc : ops[i]->arguments) {
        arguments.push_back(loc->index);
      }

      job.invocations.push_back(Invocation{
          .arguments = std::move(arguments),
          .fn = ops[i]->fn,
          .name = ops[i]->name,
      });
    }
  }

  // ### Memory Planning
  struct MemoryAllocation {
    size_t size;
    size_t align;
    Vector<size_t> offsets;
  };
  MemoryAllocation allocation;
  { // host-memory-layout
    assert(locations.size() == ctx()->memory_index);
    allocation.offsets.resize(locations.size());
    size_t maxAlign = alignof(JobHandle);
    size_t offset = sizeof(JobHandle) * jobs.size();
    // NOTE: simplest possible plan.
    for (uint32_t i = 0; i < locations.size(); ++i) {
      const auto *loc = locations[i];
      maxAlign = std::max(maxAlign, loc->align);

      offset = memory::align_up(offset, loc->align);
      allocation.offsets[loc->index] = offset;
      offset += loc->size;
    }
    offset = memory::align_up(offset, maxAlign);
    allocation.size = offset;
    allocation.align = maxAlign;
  }

  // ### tmp sync runtime.

  jit::Module m;
  jit::Pointer storage = m.storage(allocation.size, allocation.align);

  { // constant initalizers.
    jit::Function init =
        m.def("init", jit::Linkage::Internal,
              [&](jit::BodyBuilder &body, jit::Pointer) noexcept {
                model->given([&](Any<MemoryLocation> loc, Any<Constant> c) {
                  for (const auto &m : *context->const_initalized(loc, c)) {
                    MemoryLocation *location = m[loc];
                    Constant *constant = m[c];
                    size_t offset = allocation.offsets[location->index];
                    assert(location->size == constant->data.size());

                    // body.copy(storage + offset)
                    body.store(storage + offset, constant->data.data(),
                               location->size, location->align);
                  }
                });
              });
    m.on_load(init);
  }
  {
    Vector<const MemoryLocation *> externals;
    for (const MemoryLocation *loc : locations) {
      if (loc->external) {
        externals.push_back(loc);
      }
    }
    struct TryBindCall {
      const BindInfo *info;
      const char *name;
      void *destination;
      bool matched;
    };

    auto try_bind = jit::capture([](void *argument) noexcept {
      auto &call = *static_cast<TryBindCall *>(argument);
      if (!call.matched && std::strcmp(call.info->name, call.name) == 0) {
        std::memcpy(call.destination, call.info->ptr, call.info->size);
        call.matched = true;
      }
    });

    m.def("bind", jit::Linkage::External,
          [&](jit::BodyBuilder &body, jit::Pointer arg) noexcept {
            jit::Pointer call =
                body.alloca(sizeof(TryBindCall), alignof(TryBindCall));
            body.store(call + offsetof(TryBindCall, info), arg);
            body.store(call + offsetof(TryBindCall, matched), false);

            for (const MemoryLocation *loc : externals) {
              jit::Pointer name = m.constant(
                  loc->name.c_str(), loc->name.size() + 1, alignof(char));
              body.store(call + offsetof(TryBindCall, name), name);
              body.store(call + offsetof(TryBindCall, destination),
                         storage + allocation.offsets[loc->index]);
              body.call(try_bind, call);
            }
          });
  }

  struct AcquireCall {
    SubmitInfo *runtime;
    JobHandle *result;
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

  jit::FnCapture acquire = jit::capture([](void *argument) noexcept {
    auto *call = static_cast<AcquireCall *>(argument);
    *call->result = call->runtime->acquire(call->runtime->scheduler);
  });

  jit::FnCapture addDependency = jit::capture([](void *argument) noexcept {
    auto *call = static_cast<AddDependencyCall *>(argument);
    call->runtime->add_dependency(call->runtime->scheduler, *call->job,
                                  *call->dependency);
  });

  jit::FnCapture submit = jit::capture([](void *argument) noexcept {
    auto *call = static_cast<SubmitCall *>(argument);
    call->runtime->submit(call->runtime->scheduler, *call->job, call->entry,
                          nullptr);
  });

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
                    const size_t offset = allocation.offsets[memoryIndex];
                    body.store(argv + i * sizeof(void *), storage + offset);
                  }
                  body.call(invoc.fn.value(), argv);
                }
              });
  }

  m.def("submit", jit::Linkage::External,
        [&](jit::BodyBuilder &body, jit::Pointer abi) {
          jit::Pointer addDependencyAbi = body.alloca(
              sizeof(AddDependencyCall), alignof(AddDependencyCall));
          body.store(addDependencyAbi + offsetof(AddDependencyCall, runtime),
                     abi);

          for (size_t j = 0; j < jobs.size(); ++j) {
            const auto &job = jobs[j];
            jit::Pointer acquireAbi =
                body.alloca(sizeof(AcquireCall), alignof(AcquireCall));
            body.store(acquireAbi + offsetof(AcquireCall, runtime), abi);
            body.store(acquireAbi + offsetof(AcquireCall, result),
                       storage + j * sizeof(JobHandle));
            body.call(acquire, acquireAbi);

            if (!job.dependencies.empty()) {
              body.store(addDependencyAbi + offsetof(AddDependencyCall, job),
                         storage + j * sizeof(JobHandle));
              for (const size_t dep : job.dependencies) {
                body.store(addDependencyAbi +
                               offsetof(AddDependencyCall, dependency),
                           storage + dep * sizeof(JobHandle));
                body.call(addDependency, addDependencyAbi);
              }
            }

            jit::Pointer submitAbi =
                body.alloca(sizeof(SubmitCall), alignof(SubmitCall));
            body.store(submitAbi + offsetof(SubmitCall, runtime), abi);
            body.store(submitAbi + offsetof(SubmitCall, job),
                       storage + j * sizeof(JobHandle));
            body.store(submitAbi + offsetof(SubmitCall, entry), jobFns[j]);
            body.call(submit, submitAbi);
          }
        });

  jit::Dylib dylib = m.compile();
  assert(!dylib.bytes().empty());
  return dylib;
}

} // namespace strobe::flowlog::intr
