#include "strobe/flowlog/intr/intr.hpp"
#include "strobe/core/containers/bitvec.hpp"
#include "strobe/core/containers/vector.hpp"
#include "strobe/core/graph/algorithms/topological_sort.hpp"
#include "strobe/core/graph/graph_builder.hpp"
#include "strobe/core/memory/align.hpp"
#include "strobe/core/memory/box.hpp"
#include "strobe/core/memory/monotonic_pool_allocator.hpp"
#include "strobe/core/sync/allocator.hpp"
#include "strobe/core/sync/job_id.hpp"
#include "strobe/core/sync/job_scheduler.hpp"
#include "strobe/flowlog/abi.hpp"
#include "strobe/flowlog/intr/codegen.hpp"
#include "strobe/flowlog/intr/entry_model.hpp"
#include "strobe/flowlog/intr/logical_model.hpp"
#include "strobe/flowlog/intr/memory_plan.hpp"
#include "strobe/flowlog/intr/operation.hpp"
#include "strobe/flowlog/intr/op_model.hpp"
#include "strobe/flowlog/intr/task_model.hpp"
#include "strobe/jit/jit.hpp"
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <stdexcept>
#include <tracy/Tracy.hpp>
#include <type_traits>
#include <utility>
#include <variant>

namespace strobe::flowlog::intr {

static Box<LogicalModel> m_context;

void begin_ctx() { m_context = make_box<LogicalModel, Mallocator>({}); }

LogicalModel *ctx() noexcept {
  assert(m_context);
  return m_context.get();
}

Operation *emit_op(jit::FnCapture fn) noexcept { return ctx()->emit_op(fn); }

Operation *emit_noop() noexcept { return ctx()->emit_noop(); }

void mark_static(Operation *op) noexcept { ctx()->mark_static(op); }

void reads_memory(Operation *op, MemoryLocation *loc) noexcept {
  ctx()->reads_memory(op, loc);
}
void writes_memory(Operation *op, MemoryLocation *loc) noexcept {
  ctx()->writes_memory(op, loc);
}
void constructs_memory(Operation *op, MemoryLocation *loc) noexcept {
  ctx()->constructs_memory(op, loc);
}
void modifies_memory(Operation *op, MemoryLocation *loc) noexcept {
  ctx()->modifies_memory(op, loc);
}
void serializes_memory(Operation *op, MemoryLocation *loc) noexcept {
  ctx()->serializes_memory(op, loc);
}

[[nodiscard]] MemoryLocation *make_memory(size_t size, size_t align,
                                          std::string_view name) noexcept {
  return ctx()->make_memory(size, align, name);
}

void mark_external(MemoryLocation *loc) noexcept { ctx()->mark_external(loc); }

void discard(MemoryLocation *loc) noexcept { ctx()->emit_discard(loc); }

void task_fork(bool weak) noexcept { ctx()->emit_fork(weak); }

// static Graph<Block *> build_task_graph() {
//   auto *context = ctx();
//   Model *model = &context->model;
//   // ### Task Graph
//   GraphBuilder<Block *> taskGraph;
//   model->given([&](Any<Block> t1) noexcept {
//     Vector<NodeId> nodes;
//     for (const auto &m : *context->op_block(t1)) {
//       nodes.push_back(taskGraph.addNode(m[t1]));
//     }
//     for (const NodeId node : nodes) {
//       Block *task = taskGraph.get(node);
//       for (const auto &m : *context->task_dependency(task, t1)) {
//         Task *dependency = m[t1];
//         for (const NodeId dst : nodes) {
//           if (taskGraph.get(dst) == dependency) {
//             taskGraph.addEdge(node, dst);
//             break;
//           }
//         }
//       }
//     }
//   });
//   return taskGraph.finish();
// }
//
// // Physical-Model
//
// struct InvocRef {
//   uint32_t entry;
//   uint32_t job;
//   uint32_t invocation;
// };
//
// struct Resource {
//   uint32_t size;
//   uint32_t align;
//   InvocRef begin;
//   InvocRef end;
// };
//
// struct ResourceRef {
//   size_t index : 62;
//   size_t first_access : 1;
//   size_t final_access : 1;
// };
//
// struct Invocation {
//   jit::FnCapture fn;
//   SmallVector<ResourceRef, 4> arguments;
// };
//
// struct JmpIf {
//   ResourceRef condition;
//   int32_t reljmp;
// };
//
// using Instruction = std::variant<Invocation, JmpIf>;
//
// struct JidRef {
//   size_t index;
// };
//
// struct External {
//   std::string name;
//   ResourceRef resource;
//   JidRef touch;
// };
//
// struct Job {
//   size_t bss_jid;
//   Vector<Invocation> invocations;
//   Vector<JidRef> bss_dependencies;
//   Vector<JidRef> bss_publish_slots;
// };
//
// struct Entry {
//   Vector<Job> cmds;
//   bool yield;
//   int32_t reljump; // next entry
// };
//
// struct HostExecutionPlan {
//   Vector<Entry> entries;
//   Vector<External> externals;
// };
//
// static HostExecutionPlan materialize(Graph<Block *> logical) {
//   auto *context = ctx();
//   Model *model = &context->model;
//
//   // 1. build graph and resources, while continugously constructing
//   dependency
//   // storage layout. may include multiple instantion of the same underlying
//   // logical object.
//
//   // 2. linearize jobs (topological sort like we did before)
//   // 3. Place inter submit dependencies
//   //    - maybe it's preferrable to just derive this manually here
//   //      instead of relying on the statisfied logic, because the
//   //      logical model shouldn't really have knowledge about the fact that
//   //      instantiated it multiple times and we already have op begin and end
//   //      lifetime markers.
//
//   // 4. plan resource bss layout
//
//   // return PhysicalModel{};
// }
//
// struct InvocationDep {
//   Vector<size_t> arguments; // indexes allocation.offsets
//   std::optional<jit::FnCapture> fn;
//   std::string name;
// };
//
// struct JobInfo {
//   Vector<InvocationDep> invocations;
//   Vector<size_t> dependencies;
//   Vector<size_t> publish_slots;
// };
//
// static Graph<Operation *> build_op_graph(span<Operation *> ops) {
//   auto *context = ctx();
//   GraphBuilder<Operation *> graph;
//   for (Operation *op : ops) {
//     graph.addNode(op);
//   }
//
//   for (size_t source = 0; source < ops.size(); ++source) {
//     for (size_t target = 0; target < ops.size(); ++target) {
//       if (*context->op_happens_before(ops[source], ops[target])) {
//         graph.addEdge(NodeId{source}, NodeId{target});
//       }
//     }
//   }
//   return graph.finish();
// }
//
// static Vector<Operation *> linearize_ops(const Graph<Operation *> &graph) {
//   // reverse kahan topological sort, with memory usage tie breaker.
//   // traversing from the back the sort preferrs seen locations, as
//   // this moves last usages of a resource later in the reverse order
//   // (i.e. earlier in the forward order => eager destruction)
//   auto *context = ctx();
//   BitVector seen_loc(context->memory_count());
//   Vector<uint32_t> remaining_successors(graph.nodeCount());
//   Vector<NodeId> ready;
//   Vector<Operation *> order;
//   order.reserve(graph.nodeCount());
//
//   for (uint32_t i = 0; i < graph.nodeCount(); ++i) {
//     NodeId node{i};
//     remaining_successors[i] = graph.outdeg(node);
//     if (remaining_successors[i] == 0) {
//       ready.push_back(node);
//     }
//   }
//
//   const auto touches_seen_location = [&](const Operation *op) {
//     return std::ranges::any_of(op->arguments, [&](const MemoryLocation *loc)
//     {
//       return seen_loc.test(loc->index);
//     });
//   };
//
//   while (!ready.empty()) {
//     auto next = std::ranges::max_element(ready, [&](NodeId lhs, NodeId rhs) {
//       Operation *left = graph.get(lhs);
//       Operation *right = graph.get(rhs);
//       const bool left_seen = touches_seen_location(left);
//       const bool right_seen = touches_seen_location(right);
//       if (left_seen != right_seen) {
//         return right_seen;
//       }
//       return *context->op_program_order(left, right);
//     });
//     const NodeId node = *next;
//     *next = ready.back();
//     ready.pop_back();
//
//     Operation *op = graph.get(node);
//     order.push_back(op);
//     for (const MemoryLocation *loc : op->arguments) {
//       seen_loc.set(loc->index);
//     }
//
//     for (EdgeId edge : graph.incoming(node)) {
//       const NodeId predecessor = graph.src(edge);
//       if (--remaining_successors[*predecessor] == 0) {
//         ready.push_back(predecessor);
//       }
//     }
//   }
//
//   assert(order.size() == graph.nodeCount());
//   std::ranges::reverse(order);
//   return order;
// }
//
// static Vector<JobInfo> linearize_jobs(const Graph<Block *> &graph,
//                                       span<const size_t>
//                                       external_job_indices) {
//   auto *context = ctx();
//   Model *model = &context->model;
//
//   Vector<NodeId> order = graph::topological_sort(graph);
//
//   Vector<JobInfo> jobs;
//   jobs.reserve(graph.nodeCount());
//
//   for (NodeId nid : order) {
//     Block *task = graph.get(nid);
//     auto &job = jobs.emplace_back();
//     job.dependencies.reserve(graph.indeg(nid));
//     for (EdgeId eid : graph.incoming(nid)) {
//       NodeId src = graph.src(eid);
//       size_t index =
//           std::distance(order.begin(), std::ranges::find(order, src));
//       job.dependencies.push_back(index);
//     }
//
//     const size_t job_index = jobs.size() - 1;
//     model->given([&](Any<Block> predecessor) {
//       for (const auto &match :
//            *context->inter_submit_dependency(predecessor, task)) {
//         Task *previous_task = match[predecessor];
//         const auto previous_node = std::ranges::find_if(
//             order, [&](NodeId id) { return graph.get(id) == previous_task;
//             });
//         const size_t previous_index =
//             std::distance(order.begin(), previous_node);
//         // Reduced cross-submit edges can use slots that still hold old
//         handles. if (previous_node == order.end() || previous_index <
//         job_index) {
//           throw std::logic_error(
//               "Flowlog cannot reuse the previous job handle");
//         }
//         job.dependencies.push_back(previous_index);
//       }
//     });
//
//     Vector<Operation *> ops;
//     model->given([&](Any<Operation> op) noexcept {
//       for (const auto &m : *context->task_contains(task, op)) {
//         ops.push_back(m[op]);
//       }
//     });
//
//     Graph<Operation *> graph = build_op_graph(ops);
//     Vector<Operation *> linearized_ops = linearize_ops(graph);
//
//     job.invocations.reserve(linearized_ops.size());
//     for (uint32_t i = 0; i < linearized_ops.size(); ++i) {
//       const Operation *op = linearized_ops[i];
//       if (op->tag != OperationTag::None) {
//         const MemoryLocation *loc = op->arguments.front();
//         if (loc->external) {
//           const size_t slot = external_job_indices[loc->index];
//           if (op->tag == OperationTag::LifetimeBegin) {
//             job.dependencies.push_back(slot);
//           } else {
//             job.publish_slots.push_back(slot);
//           }
//         }
//       }
//
//       Vector<size_t> arguments;
//       for (MemoryLocation *loc : op->arguments) {
//         arguments.push_back(loc->index);
//       }
//       job.invocations.push_back(InvocationDep{
//           .arguments = std::move(arguments),
//           .fn = op->fn,
//           .name = op->name,
//       });
//     }
//   }
//   return jobs;
// }
//
// struct JobLayout {
//   size_t slot_count;
//   Vector<size_t> external_job_indices;
// };
//
// static JobLayout plan_job_layout(span<MemoryLocation *const> locations,
//                                  size_t job_count) {
//   JobLayout layout;
//   layout.slot_count = job_count;
//   layout.external_job_indices.resize(locations.size());
//   for (const MemoryLocation *loc : locations) {
//     if (loc->external) {
//       layout.external_job_indices[loc->index] = layout.slot_count++;
//     }
//   }
//   return layout;
// }
//
// struct ResourceLayout {
//   size_t size;
//   size_t align;
//   Vector<size_t> offsets;
// };
//
// static ResourceLayout
// plan_resource_layout(span<MemoryLocation *const> locations) {
//   assert(locations.size() == ctx()->memory_count());
//   ResourceLayout layout;
//   layout.align = 1;
//   layout.offsets.resize(locations.size());
//   size_t offset = 0;
//   for (const MemoryLocation *loc : locations) {
//     layout.align = std::max(layout.align, loc->align);
//     offset = memory::align_up(offset, loc->align);
//     layout.offsets[loc->index] = offset;
//     offset += loc->size;
//   }
//   layout.size = memory::align_up(offset, layout.align);
//   return layout;
// }
//
// struct TryBindCall {
//   const BindInfo *info;
//   const char *name;
//   void *destination;
//   bool matched;
// };
//
// struct TryTouchCall {
//   TouchInfo *info;
//   const char *name;
//   JobHandle *slot;
//   bool matched;
// };
//
// struct AcquireCall {
//   SubmitInfo *runtime;
//   JobHandle result;
// };
//
// struct AddDependencyCall {
//   SubmitInfo *runtime;
//   JobHandle *job;
//   JobHandle *dependency;
// };
//
// struct SubmitCall {
//   SubmitInfo *runtime;
//   JobHandle *job;
//   JobEntry entry;
// };
//
// struct Buildins {
//   jit::FnCapture try_bind;
//   jit::FnCapture try_touch;
//   jit::FnCapture acquire;
//   jit::FnCapture addDependency;
//   jit::FnCapture submit;
// };
//
// static Buildins capture_buildins() {
//   auto try_bind = jit::capture([](void *argument) noexcept {
//     auto &call = *static_cast<TryBindCall *>(argument);
//     if (!call.matched && std::strcmp(call.info->name, call.name) == 0) {
//       std::memcpy(call.destination, call.info->ptr, call.info->size);
//       call.matched = true;
//     }
//   });
//   auto try_touch = jit::capture([](void *argument) noexcept {
//     auto &call = *static_cast<TryTouchCall *>(argument);
//     if (!call.matched && std::strcmp(call.info->name, call.name) == 0) {
//       std::swap(*call.slot, call.info->jid);
//       call.matched = true;
//     }
//   });
//   jit::FnCapture acquire = jit::capture([](void *argument) noexcept {
//     auto *call = static_cast<AcquireCall *>(argument);
//     call->result = call->runtime->acquire(call->runtime->scheduler);
//   });
//
//   jit::FnCapture addDependency = jit::capture([](void *argument) noexcept {
//     auto *call = static_cast<AddDependencyCall *>(argument);
//     const JobHandle dependency = *call->dependency;
//     if (dependency != no_job) {
//       call->runtime->add_dependency(call->runtime->scheduler, *call->job,
//                                     dependency);
//     }
//   });
//
//   jit::FnCapture submit = jit::capture([](void *argument) noexcept {
//     auto *call = static_cast<SubmitCall *>(argument);
//     call->runtime->submit(call->runtime->scheduler, *call->job, call->entry,
//                           nullptr);
//   });
//   return Buildins{
//       .try_bind = try_bind,
//       .try_touch = try_touch,
//       .acquire = acquire,
//       .addDependency = addDependency,
//       .submit = submit,
//   };
// }
//
// static void def_init(jit::Module &m, const JobLayout &job_layout,
//                      jit::Pointer job_handles,
//                      const ResourceLayout &resource_layout,
//                      jit::Pointer resource_storage) {
//   auto *context = ctx();
//   Model *model = &context->model;
//   jit::Function init =
//       m.def("init", jit::Linkage::Internal,
//             [&](jit::BodyBuilder &body, jit::Pointer) noexcept {
//               for (size_t j = 0; j < job_layout.slot_count; ++j) {
//                 body.store(job_handles + j * sizeof(JobHandle), no_job);
//               }
//               model->given([&](Any<MemoryLocation> loc, Any<Constant> c) {
//                 for (const auto &m : *context->const_initalized(loc, c)) {
//                   MemoryLocation *location = m[loc];
//                   Constant *constant = m[c];
//                   size_t offset = resource_layout.offsets[location->index];
//                   assert(location->size == constant->data.size());
//
//                   body.store(resource_storage + offset,
//                   constant->data.data(),
//                              location->size, location->align);
//                 }
//               });
//             });
//   m.on_load(init);
// }
//
// static void def_bind(jit::Module &m, const ResourceLayout &layout,
//                      jit::Pointer resource_storage,
//                      span<MemoryLocation *const> locations,
//                      const Buildins &buildins) {
//   Vector<const MemoryLocation *> externals;
//   for (const MemoryLocation *loc : locations) {
//     if (loc->external) {
//       externals.push_back(loc);
//     }
//   }
//
//   m.def("bind", jit::Linkage::External,
//         [&](jit::BodyBuilder &body, jit::Pointer arg) noexcept {
//           jit::Pointer call =
//               body.alloca(sizeof(TryBindCall), alignof(TryBindCall));
//           body.store(call + offsetof(TryBindCall, info), arg);
//           body.store(call + offsetof(TryBindCall, matched), false);
//
//           for (const MemoryLocation *loc : externals) {
//             jit::Pointer name = m.constant(loc->name.c_str(),
//                                            loc->name.size() + 1,
//                                            alignof(char));
//             body.store(call + offsetof(TryBindCall, name), name);
//             body.store(call + offsetof(TryBindCall, destination),
//                        resource_storage + layout.offsets[loc->index]);
//             body.call(buildins.try_bind, call);
//           }
//         });
// }
//
// static void def_touch(jit::Module &m, const JobLayout &layout,
//                       jit::Pointer job_handles,
//                       span<MemoryLocation *const> locations,
//                       const Buildins &buildins) {
//   m.def("touch", jit::Linkage::External,
//         [&](jit::BodyBuilder &body, jit::Pointer arg) noexcept {
//           jit::Pointer call =
//               body.alloca(sizeof(TryTouchCall), alignof(TryTouchCall));
//           body.store(call + offsetof(TryTouchCall, info), arg);
//           body.store(call + offsetof(TryTouchCall, matched), false);
//
//           for (const MemoryLocation *loc : locations) {
//             if (!loc->external) {
//               continue;
//             }
//             jit::Pointer name = m.constant(loc->name.c_str(),
//                                            loc->name.size() + 1,
//                                            alignof(char));
//             const size_t job_index = layout.external_job_indices[loc->index];
//             body.store(call + offsetof(TryTouchCall, name), name);
//             body.store(call + offsetof(TryTouchCall, slot),
//                        job_handles + job_index * sizeof(JobHandle));
//             body.call(buildins.try_touch, call);
//           }
//         });
// }
//
// static Vector<jit::Function> def_job_fns(jit::Module &m,
//                                          const ResourceLayout &layout,
//                                          jit::Pointer resource_storage,
//                                          span<const JobInfo> jobs) {
//   Vector<jit::Function> jobFns(jobs.size());
//   for (size_t j = 0; j < jobs.size(); ++j) {
//     const auto &job = jobs[j];
//     jobFns[j] = m.def(
//         fmt::format("job_{}", j), jit::Linkage::Internal,
//         [&](jit::BodyBuilder &body, jit::Pointer) noexcept {
//           for (const InvocationDep &invoc : job.invocations) {
//             if (!invoc.fn.has_value()) {
//               continue; // noop.
//             }
//
//             jit::Pointer argv = body.alloca(
//                 sizeof(void *) * invoc.arguments.size(), alignof(void *));
//             for (size_t i = 0; i < invoc.arguments.size(); ++i) {
//               const size_t memoryIndex = invoc.arguments[i];
//               const size_t offset = layout.offsets[memoryIndex];
//               body.store(argv + i * sizeof(void *), resource_storage +
//               offset);
//             }
//             body.call(invoc.fn.value(), argv);
//           }
//         });
//   }
//   return jobFns;
// }
//
// static void def_submit(jit::Module &m, jit::Pointer job_handles,
//                        span<const JobInfo> jobs,
//                        span<const jit::Function> job_fns,
//                        const Buildins &buildins) {
//   m.def("submit", jit::Linkage::External,
//         [&](jit::BodyBuilder &body, jit::Pointer abi) {
//           jit::Pointer acquireAbi =
//               body.alloca(sizeof(AcquireCall), alignof(AcquireCall));
//           body.store(acquireAbi + offsetof(AcquireCall, runtime), abi);
//           const jit::Pointer current_job =
//               acquireAbi + offsetof(AcquireCall, result);
//
//           jit::Pointer addDependencyAbi = body.alloca(
//               sizeof(AddDependencyCall), alignof(AddDependencyCall));
//           body.store(addDependencyAbi + offsetof(AddDependencyCall, runtime),
//                      abi);
//           body.store(addDependencyAbi + offsetof(AddDependencyCall, job),
//                      current_job);
//
//           for (size_t j = 0; j < jobs.size(); ++j) {
//             const auto &job = jobs[j];
//             body.call(buildins.acquire, acquireAbi);
//
//             // Earlier job slots hold current handles. The remaining job
//             slots
//             // hold previous handles, followed by the external prerequisites.
//             for (const size_t dep : job.dependencies) {
//               body.store(addDependencyAbi +
//                              offsetof(AddDependencyCall, dependency),
//                          job_handles + dep * sizeof(JobHandle));
//               body.call(buildins.addDependency, addDependencyAbi);
//             }
//
//             // A previous dependency may read this job's own slot.
//             const jit::Pointer job_slot = job_handles + j *
//             sizeof(JobHandle); body.copy<JobHandle>(job_slot, current_job);
//
//             jit::Pointer submitAbi =
//                 body.alloca(sizeof(SubmitCall), alignof(SubmitCall));
//             body.store(submitAbi + offsetof(SubmitCall, runtime), abi);
//             body.store(submitAbi + offsetof(SubmitCall, job), job_slot);
//             body.store(submitAbi + offsetof(SubmitCall, entry), job_fns[j]);
//             body.call(buildins.submit, submitAbi);
//
//             for (const size_t slot : job.publish_slots) {
//               body.copy<JobHandle>(job_handles + slot * sizeof(JobHandle),
//                                    current_job);
//             }
//           }
//         });
// }

jit::Dylib end_ctx(std::uint32_t pipeline_depth) {

  auto *context = ctx();
  context->finalize();
  auto task_model = compiler::build_task_model(compiler::build_op_model(context));
  compiler::coalesce_tasks(task_model);

  // auto *context = ctx();
  // context->finalize();
  // Model *model = &context->model;
  // auto locations = model->all_of<MemoryLocation>();
  //
  // Graph<Block *> logical = build_task_graph();
  //
  // HostExecutionPlan physical = materialize(logical);
  //
  // JobLayout job_layout = plan_job_layout(locations, logical.nodeCount());
  //
  // Vector<JobInfo> jobs =
  //     linearize_jobs(logical, job_layout.external_job_indices);
  //
  // ResourceLayout resource_layout = plan_resource_layout(locations);
  //
  // // ### tmp sync runtime.
  //
  // Buildins buildins = capture_buildins();

  // jit::Pointer job_handles =
  //     m.storage(job_layout.slot_count * sizeof(JobHandle),
  //     alignof(JobHandle));
  // jit::Pointer resource_storage =
  //     m.storage(resource_layout.size, resource_layout.align);
  // def_init(m, job_layout, job_handles, resource_layout, resource_storage);
  // def_bind(m, resource_layout, resource_storage, locations, buildins);
  // def_touch(m, job_layout, job_handles, locations, buildins);
  // Vector<jit::Function> job_fns =
  //     def_job_fns(m, resource_layout, resource_storage, jobs);
  // def_submit(m, job_handles, jobs, job_fns, buildins);

  const auto entry_model = compiler::build_entry_model(task_model, pipeline_depth);
  const auto memory_plan = compiler::plan_memory(entry_model);
  auto module = compiler::codegen(entry_model, memory_plan);
  jit::Dylib dylib = module.compile();
  assert(!dylib.bytes().empty());
  return dylib;
}

} // namespace strobe::flowlog::intr
