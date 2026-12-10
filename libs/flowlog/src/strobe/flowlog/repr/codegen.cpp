#include "strobe/flowlog/repr/codegen.hpp"
#include "strobe/core/containers/small_vector.hpp"
#include "strobe/core/containers/span.hpp"
#include "strobe/flowlog/abi.hpp"
#include "strobe/flowlog/compiler/submit_dependencies.hpp"
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fmt/format.h>
#include <utility>

namespace strobe::flowlog::repr::compiler {

namespace {

using flowlog::compiler::detail::AddDependenciesCall;

struct TryBindCall {
  const BindInfo *info;
  const char *name;
  void *destination;
  bool matched;
};

struct TryTouchCall {
  TouchInfo *info;
  const char *name;
  JobHandle *slot;
  bool matched;
};

struct AcquireCall {
  const SubmitInfo *runtime;
  JobHandle *result;
};

struct SubmitCall {
  const SubmitInfo *runtime;
  const JobHandle *job;
  JobEntry entry;
  const std::uint8_t *guard;
  JobEntry initialized_entry;
};

struct DestroyCall {
  const std::uint8_t *guard;
  JobEntry destructor;
  void *argument;
};

struct Buildins {
  jit::FnCapture try_bind;
  jit::FnCapture try_touch;
  jit::FnCapture acquire;
  jit::FnCapture add_dependencies;
  jit::FnCapture submit;
  jit::FnCapture destroy_if_constructed;
};

Buildins capture_buildins() {
  return {
      .try_bind = jit::capture([](void *argument) noexcept {
        auto &call = *static_cast<TryBindCall *>(argument);
        if (!call.matched && std::strcmp(call.info->name, call.name) == 0) {
          std::memcpy(call.destination, call.info->ptr, call.info->size);
          call.matched = true;
        }
      }),
      .try_touch = jit::capture([](void *argument) noexcept {
        auto &call = *static_cast<TryTouchCall *>(argument);
        if (!call.matched && std::strcmp(call.info->name, call.name) == 0) {
          std::swap(*call.slot, call.info->jid);
          call.matched = true;
        }
      }),
      .acquire = jit::capture([](void *argument) noexcept {
        const auto &call = *static_cast<AcquireCall *>(argument);
        *call.result = call.runtime->acquire(call.runtime->scheduler);
      }),
      .add_dependencies = flowlog::compiler::detail::capture_add_dependencies(),
      .submit = jit::capture([](void *argument) noexcept {
        const auto &call = *static_cast<SubmitCall *>(argument);
        const JobEntry entry =
            call.guard && *call.guard ? call.initialized_entry : call.entry;
        call.runtime->submit(call.runtime->scheduler, *call.job, entry,
                             nullptr);
      }),
      .destroy_if_constructed = jit::capture([](void *argument) noexcept {
        const auto &call = *static_cast<DestroyCall *>(argument);
        if (*call.guard) {
          call.destructor(call.argument);
        }
      }),
  };
}

void def_bind(jit::Module &module, span<const External> externals,
              const MemoryPlan &memory_plan, jit::Pointer storage,
              const Buildins &buildins) {
  module.def(
      "bind", jit::Linkage::External,
      [&](jit::BodyBuilder &body, jit::Pointer info) {
        const auto call =
            body.alloca(sizeof(TryBindCall), alignof(TryBindCall));
        body.store(call + offsetof(TryBindCall, info), info);
        body.store(call + offsetof(TryBindCall, matched), false);
        for (const External &external : externals) {
          const auto name = module.constant(
              external.name.c_str(), external.name.size() + 1, alignof(char));
          body.store(call + offsetof(TryBindCall, name), name);
          body.store(call + offsetof(TryBindCall, destination),
                     storage + memory_plan.resource_offsets[external.resource]);
          body.call(buildins.try_bind, call);
        }
      });
}

void def_touch(jit::Module &module, span<const External> externals,
               jit::Pointer job_handles, const Buildins &buildins) {
  module.def(
      "touch", jit::Linkage::External,
      [&](jit::BodyBuilder &body, jit::Pointer info) {
        const auto call =
            body.alloca(sizeof(TryTouchCall), alignof(TryTouchCall));
        body.store(call + offsetof(TryTouchCall, info), info);
        body.store(call + offsetof(TryTouchCall, matched), false);
        for (const External &external : externals) {
          const auto name = module.constant(
              external.name.c_str(), external.name.size() + 1, alignof(char));
          body.store(call + offsetof(TryTouchCall, name), name);
          body.store(call + offsetof(TryTouchCall, slot),
                     job_handles + external.handle_slot * sizeof(JobHandle));
          body.call(buildins.try_touch, call);
        }
      });
}

struct JobFunctions {
  jit::Function entry;
  jit::Function initialized_entry;
  SmallVector<size_t> guards;
};

jit::Pointer emit_arguments(jit::Module &module, jit::BodyBuilder &body,
                            span<const InvocationArg> arguments,
                            const MemoryPlan &memory_plan,
                            jit::Pointer storage) {
  const auto argv =
      body.alloca(arguments.size() * sizeof(void *), alignof(void *));
  for (size_t i = 0; i < arguments.size(); ++i) {
    const auto &argument = arguments[i];
    jit::Pointer address;
    if (const auto *resource = std::get_if<resource_id>(&argument)) {
      address = storage + memory_plan.resource_offsets[*resource];
    } else {
      const auto &bytes = std::get<Vector<std::byte>>(argument);
      address = module.constant(bytes.data(), bytes.size(), alignof(std::byte));
    }
    body.store(argv + i * sizeof(void *), address);
  }
  return argv;
}

void emit_invocations(jit::Module &module, jit::BodyBuilder &body,
                      const Job &job, const MemoryPlan &memory_plan,
                      span<const Invocation> invocations, jit::Pointer storage,
                      bool initialized = false) {
  for (invocation_id id : job.invocations) {
    const Invocation &invocation = invocations[id];
    const auto &fn = invocation.operation->fn;
    if (!fn || (initialized && invocation.lazy_result)) {
      continue;
    }

    body.call(*fn, emit_arguments(module, body, invocation.arguments,
                                  memory_plan, storage));
  }
}

jit::Function def_job(jit::Module &module, const Job &job,
                      const MemoryPlan &memory_plan,
                      span<const Invocation> invocations, jit::Pointer storage,
                      bool initialized = false) {
  return module.def(
      fmt::format("job_{}{}", job.index, initialized ? "_initialized" : ""),
      jit::Linkage::Internal, [&](jit::BodyBuilder &body, jit::Pointer) {
        emit_invocations(module, body, job, memory_plan, invocations, storage,
                         initialized);
      });
}

void def_init(jit::Module &module, const EntryModel &model,
              const MemoryPlan &memory_plan, jit::Pointer storage) {
  const auto init =
      module.def("init", jit::Linkage::Internal,
                 [&](jit::BodyBuilder &body, jit::Pointer) {
                   const auto job_handles = storage + memory_plan.jid_offset;
                   for (size_t i = 0; i < model.submits.size(); ++i) {
                     body.store(job_handles + i * sizeof(JobHandle), no_job);
                   }
                   emit_invocations(module, body, model.init, memory_plan,
                                    model.invocations, storage);
                 });
  module.on_load(init);
}

void def_shutdown(jit::Module &module, const EntryModel &model,
                           const MemoryPlan &memory_plan, jit::Pointer storage,
                           const Buildins &buildins) {
  const auto shutdown = module.def(
      "shutdown", jit::Linkage::Internal,
      [&](jit::BodyBuilder &body, jit::Pointer) {
        for (invocation_id id : model.shutdown.invocations) {
          const Invocation &invocation = model.invocations[id];
          const auto &fn = invocation.operation->fn;
          if (!fn) {
            continue;
          }

          const auto argv = emit_arguments(module, body, invocation.arguments,
                                           memory_plan, storage);
          const auto resource =
              std::get<resource_id>(invocation.arguments.front());
          const auto guard = memory_plan.construction_guard_offsets[resource];
          if (!guard) {
            body.call(*fn, argv);
            continue;
          }

          const auto destructor = module.def(
              fmt::format("destroy_{}", id), jit::Linkage::Internal,
              [&](jit::BodyBuilder &destructor_body, jit::Pointer argument) {
                destructor_body.call(*fn, argument);
              });
          const auto call =
              body.alloca(sizeof(DestroyCall), alignof(DestroyCall));
          body.store(call + offsetof(DestroyCall, guard), storage + *guard);
          body.store(call + offsetof(DestroyCall, destructor), destructor);
          body.store(call + offsetof(DestroyCall, argument), argv);
          body.call(buildins.destroy_if_constructed, call);
        }
      });
  module.on_unload(shutdown);
}

Vector<jit::Function> def_entries(jit::Module &module, const EntryModel &model,
                                  const MemoryPlan &memory_plan,
                                  span<const JobFunctions> jobs,
                                  jit::Pointer storage,
                                  const Buildins &buildins) {
  const auto job_handles = storage + memory_plan.jid_offset;
  const auto stored_handle = [&](slot_id slot) {
    return job_handles + slot * sizeof(JobHandle);
  };

  const auto current_entry = storage + memory_plan.entry_offset;
  Vector<jit::Function> entries(model.entries.size());
  for (const Entry &entry : model.entries) {
    const auto index = static_cast<std::uint32_t>(entry.index);
    const std::uint32_t next_entry =
        index + 1 == model.entries.size()
            ? static_cast<std::uint32_t>(model.cycle_start)
            : index + 1;
    std::size_t max_dependencies = 0;
    for (const auto slot : entry.nodes) {
      max_dependencies =
          std::max(max_dependencies, model.submits[slot].dependencies.size());
    }
    entries[index] = module.def(
        fmt::format("entry_{}", entry.index), jit::Linkage::Internal,
        [&](jit::BodyBuilder &body, jit::Pointer runtime) {
          const auto current_handles = body.alloca(
              entry.nodes.size() * sizeof(JobHandle), alignof(JobHandle));
          const auto current_handle = [&](std::size_t index) {
            return current_handles + index * sizeof(JobHandle);
          };
          const auto acquire =
              body.alloca(sizeof(AcquireCall), alignof(AcquireCall));
          const auto dependency = body.alloca(sizeof(AddDependenciesCall),
                                              alignof(AddDependenciesCall));
          const auto prerequisites = body.alloca(
              max_dependencies * sizeof(JobHandle), alignof(JobHandle));
          const auto submit =
              body.alloca(sizeof(SubmitCall), alignof(SubmitCall));
          body.store(acquire + offsetof(AcquireCall, runtime), runtime);
          body.store(dependency + offsetof(AddDependenciesCall, runtime),
                     runtime);
          body.store(dependency + offsetof(AddDependenciesCall, prerequisites),
                     prerequisites);
          body.store(submit + offsetof(SubmitCall, runtime), runtime);

          for (std::size_t i = 0; i < entry.nodes.size(); ++i) {
            const slot_id slot = entry.nodes[i];
            const auto &submission = model.submits[slot];
            const auto &job = jobs[*submission.job];
            const auto current_job = current_handle(i);
            body.store(acquire + offsetof(AcquireCall, result), current_job);
            body.store(submit + offsetof(SubmitCall, job), current_job);
            body.call(buildins.acquire, acquire);
            std::size_t count = 0;
            for (const auto &[prerequisite, source] : submission.dependencies) {
              auto handle = stored_handle(prerequisite);
              if (source == DependencySource::CurrentSubmit) {
                // Job slots increase in submission order.
                const auto first = entry.nodes.begin();
                const auto end = first + i;
                const auto predecessor =
                    std::lower_bound(first, end, prerequisite);
                assert(predecessor != end && *predecessor == prerequisite);
                handle = current_handle(predecessor - first);
              }
              body.copy<JobHandle>(prerequisites + count++ * sizeof(JobHandle),
                                   handle);
            }
            if (count != 0) {
              body.store(dependency + offsetof(AddDependenciesCall, job),
                         current_job);
              body.store(dependency + offsetof(AddDependenciesCall, count), count);
              body.call(buildins.add_dependencies, dependency);
            }

            body.store(submit + offsetof(SubmitCall, entry), job.entry);
            const auto guard = submit + offsetof(SubmitCall, guard);
            if (job.guards.empty()) {
              body.store(guard, static_cast<const std::uint8_t *>(nullptr));
            } else {
              // The planner queues all lazy constructors of a job together.
              body.store(guard, storage + job.guards.front());
              body.store(submit + offsetof(SubmitCall, initialized_entry),
                         job.initialized_entry);
            }
            body.call(buildins.submit, submit);
            // Shutdown drains the scheduler before reading these flags.
            for (size_t offset : job.guards) {
              body.store(storage + offset, std::uint8_t{1});
            }
          }

          // Keep the earlier handles available while queuing the whole entry.
          for (std::size_t i = 0; i < entry.nodes.size(); ++i) {
            const auto &submission = model.submits[entry.nodes[i]];
            for (slot_id publish : submission.publish_slots) {
              body.copy<JobHandle>(stored_handle(publish), current_handle(i));
            }
          }
          body.store(current_entry, next_entry);
        });
  }
  return entries;
}

void def_submit(jit::Module &module, span<const jit::Function> entries,
                jit::Pointer current_entry) {
  module.def("submit", jit::Linkage::External,
             [&](jit::BodyBuilder &body, jit::Pointer runtime) {
               body.switch_call(current_entry, entries, runtime);
             });
}

} // namespace

jit::Module codegen(const EntryModel &model, const MemoryPlan &memory_plan) {
  jit::Module module;
  const auto storage = module.storage(memory_plan.size, memory_plan.align);
  Vector<JobFunctions> jobs(model.jobs.size());
  for (const Job &job : model.jobs) {
    auto &functions = jobs[job.index];
    functions.entry =
        def_job(module, job, memory_plan, model.invocations, storage);
    for (invocation_id id : job.invocations) {
      if (const auto resource = model.invocations[id].lazy_result) {
        functions.guards.push_back(
            *memory_plan.construction_guard_offsets[*resource]);
      }
    }
    if (!functions.guards.empty()) {
      functions.initialized_entry =
          def_job(module, job, memory_plan, model.invocations, storage, true);
    }
  }
  def_init(module, model, memory_plan, storage);
  const auto buildins = capture_buildins();
  def_shutdown(module, model, memory_plan, storage, buildins);
  def_bind(module, model.externals, memory_plan, storage, buildins);
  def_touch(module, model.externals, storage + memory_plan.jid_offset,
            buildins);
  const auto entries =
      def_entries(module, model, memory_plan, jobs, storage, buildins);
  def_submit(module, entries, storage + memory_plan.entry_offset);
  return module;
}

} // namespace strobe::flowlog::repr::compiler
