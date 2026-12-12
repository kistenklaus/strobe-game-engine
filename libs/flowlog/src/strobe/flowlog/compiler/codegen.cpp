#include "strobe/flowlog/compiler/codegen.hpp"
#include "strobe/flowlog/abi.hpp"
#include "strobe/flowlog/compiler/submit_dependencies.hpp"
#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <fmt/format.h>
#include <stdexcept>
#include <utility>
#include <variant>

namespace strobe::flowlog::compiler {
namespace {

using detail::AddDependenciesCall;

struct BindCall {
  const BindInfo *info;
  const char *name;
  void *destination;
  bool matched;
};

struct TouchCall {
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
};

struct GuardedCall {
  std::uint8_t *flag;
  void *argument;
  JobEntry entry;
  bool constructed;
};

struct BranchCall {
  const bool *condition;
  JobEntry then_body;
  JobEntry else_body;
};

struct LoopCall {
  const bool *condition;
  JobEntry test;
  void *test_arguments;
  JobEntry body;
};

struct Builtins {
  jit::FnCapture bind = jit::capture([](void *argument) noexcept {
    auto &call = *static_cast<BindCall *>(argument);
    if (!call.matched && std::strcmp(call.info->name, call.name) == 0) {
      std::memcpy(call.destination, call.info->ptr, call.info->size);
      call.matched = true;
    }
  });

  jit::FnCapture touch = jit::capture([](void *argument) noexcept {
    auto &call = *static_cast<TouchCall *>(argument);
    if (!call.matched && std::strcmp(call.info->name, call.name) == 0) {
      std::swap(*call.slot, call.info->jid);
      call.matched = true;
    }
  });

  jit::FnCapture acquire = jit::capture([](void *argument) noexcept {
    const auto &call = *static_cast<AcquireCall *>(argument);
    *call.result = call.runtime->acquire(call.runtime->scheduler);
  });

  jit::FnCapture add_dependencies = detail::capture_add_dependencies();

  jit::FnCapture submit = jit::capture([](void *argument) noexcept {
    const auto &call = *static_cast<SubmitCall *>(argument);
    call.runtime->submit(call.runtime->scheduler, *call.job, call.entry,
                         nullptr);
  });

  jit::FnCapture guarded = jit::capture([](void *argument) noexcept {
    const auto &call = *static_cast<GuardedCall *>(argument);
    if (*call.flag == call.constructed) {
      call.entry(call.argument);
      *call.flag = !call.constructed;
    }
  });

  jit::FnCapture branch = jit::capture([](void *argument) noexcept {
    const auto &call = *static_cast<BranchCall *>(argument);
    const auto body = *call.condition ? call.then_body : call.else_body;
    if (body) {
      body(nullptr);
    }
  });

  jit::FnCapture loop = jit::capture([](void *argument) noexcept {
    const auto &call = *static_cast<LoopCall *>(argument);
    call.test(call.test_arguments);
    while (*call.condition) {
      call.body(nullptr);
      call.test(call.test_arguments);
    }
  });
};

class Codegen {
public:
  Codegen(const SIR &sir, const MemoryPlan &memory)
      : m_sir(sir), m_memory(memory),
        m_storage(m_module.storage(memory.size, memory.alignment)) {}

  jit::Module build() {
    Vector<jit::Function> jobs;
    jobs.reserve(m_sir.jobs.size());
    for (const auto &job : m_sir.jobs) {
      jobs.push_back(
          define_body(fmt::format("job_{}", job.index), job.invocations));
    }

    m_module.on_load(m_module.def("init", jit::Linkage::Internal,
                                  [&](jit::BodyBuilder &body, jit::Pointer) {
                                    for (std::size_t i = 0;
                                         i < m_sir.submits.size(); ++i) {
                                      body.store(handle(i), no_job);
                                    }
                                    emit_body(body, m_sir.init.invocations);
                                  }));
    m_module.on_unload(define_body("shutdown", m_sir.shutdown.invocations));

    define_bind();
    define_touch();

    Vector<jit::Function> entries;
    entries.reserve(m_sir.entries.size());
    for (const auto &entry : m_sir.entries) {
      entries.push_back(define_entry(entry, jobs));
    }
    m_module.def("submit", [&](jit::BodyBuilder &body, jit::Pointer runtime) {
      body.switch_call(m_storage + m_memory.entry_offset,
                       std::span(entries.data(), entries.size()), runtime);
    });
    return std::move(m_module);
  }

private:
  jit::Pointer resource(SIR::resource_id id) const {
    return m_storage + m_memory.resource_offsets[id];
  }

  jit::Pointer handle(std::size_t slot) const {
    return m_storage + m_memory.jid_offset + slot * sizeof(JobHandle);
  }

  jit::Function define_body(std::string_view name,
                            span<const SIR::invocation_id> invocations) {
    return m_module.def(name, jit::Linkage::Internal,
                        [&](jit::BodyBuilder &body, jit::Pointer) {
                          emit_body(body, invocations);
                        });
  }

  jit::Function define_thunk(SIR::invocation_id id, jit::FnCapture fn) {
    return m_module.def(fmt::format("invoke_{}", id), jit::Linkage::Internal,
                        [&](jit::BodyBuilder &body, jit::Pointer argument) {
                          body.call(fn, argument);
                        });
  }

  jit::Pointer emit_arguments(jit::BodyBuilder &body,
                              span<const SIR::Argument> arguments) {
    const auto argv =
        body.alloca(arguments.size() * sizeof(void *), alignof(void *));
    for (std::size_t i = 0; i < arguments.size(); ++i) {
      const auto &argument = arguments[i];
      jit::Pointer address;
      if (const auto *id = std::get_if<SIR::resource_id>(&argument)) {
        address = resource(*id);
      } else {
        const auto bytes = std::get<const ast::Literal *>(argument)->data();
        address =
            m_module.constant(bytes.data(), bytes.size(), alignof(std::byte));
      }
      body.store(argv + i * sizeof(void *), address);
    }
    return argv;
  }

  void emit_guarded(jit::BodyBuilder &body, jit::Function entry,
                    jit::Pointer argument, std::size_t guard, bool constructed) {
    const auto call = body.alloca(sizeof(GuardedCall), alignof(GuardedCall));
    body.store(call + offsetof(GuardedCall, flag), m_storage + guard);
    body.store(call + offsetof(GuardedCall, argument), argument);
    body.store(call + offsetof(GuardedCall, entry), entry);
    body.store(call + offsetof(GuardedCall, constructed), constructed);
    body.call(m_builtin.guarded, call);
  }

  void emit(jit::BodyBuilder &body, SIR::invocation_id id,
            const SIR::Call &op) {
    if (!op.fn) {
      return;
    }
    const auto argv = emit_arguments(body, op.arguments);
    const auto guard =
        op.result ? m_memory.guard_offsets[*op.result] : std::nullopt;
    if (op.lazy) {
      assert(guard);
      emit_guarded(body, define_thunk(id, *op.fn), argv, *guard, false);
    } else {
      body.call(*op.fn, argv);
      if (guard) {
        body.store(m_storage + *guard, std::uint8_t{1});
      }
    }
  }

  void emit(jit::BodyBuilder &, SIR::invocation_id,
            const SIR::DeferredDefinition &) {
    std::unreachable();
  }

  void emit(jit::BodyBuilder &body, SIR::invocation_id id,
            const SIR::ConstantDefinition &op) {
    const auto &type = *m_sir.resources[op.result].location.declaration.type;
    const auto bytes = op.value.data();
    assert(bytes.size() == type.size);
    const auto source = m_module.constant(bytes.data(), bytes.size(), type.align);
    const auto destination = resource(op.result);
    const auto guard = m_memory.guard_offsets[op.result];
    if (op.lazy) {
      assert(guard);
      const auto define = m_module.def(
          fmt::format("constant_{}", id), jit::Linkage::Internal,
          [&](jit::BodyBuilder &init, jit::Pointer result) {
            init.copy(result, source, type.size, type.align, type.align);
          });
      emit_guarded(body, define, destination, *guard, false);
    } else {
      body.copy(destination, source, type.size, type.align, type.align);
      if (guard) {
        body.store(m_storage + *guard, std::uint8_t{1});
      }
    }
  }

  void emit(jit::BodyBuilder &body, SIR::invocation_id id,
            const SIR::LifetimeEnd &op) {
    const auto guard = m_memory.guard_offsets[op.resource];
    const auto &type = *m_sir.resources[op.resource].location.declaration.type;
    if (type.destructor) {
      const auto argv = body.alloca(sizeof(void *), alignof(void *));
      body.store(argv, resource(op.resource));
      if (guard) {
        emit_guarded(body, define_thunk(id, *type.destructor), argv, *guard, true);
      } else {
        body.call(*type.destructor, argv);
      }
    } else if (guard) {
      body.store(m_storage + *guard, std::uint8_t{0});
    }
  }

  jit::Pointer condition_arguments(jit::BodyBuilder &body, jit::Pointer value,
                                   SIR::resource_id condition) {
    const auto argv = body.alloca(2 * sizeof(void *), alignof(void *));
    body.store(argv, value);
    body.store(argv + sizeof(void *), resource(condition));
    return argv;
  }

  void emit(jit::BodyBuilder &body, SIR::invocation_id id,
            const SIR::Branch &op) {
    const auto value = body.alloca(sizeof(bool), alignof(bool));
    body.call(op.to_bool, condition_arguments(body, value, op.condition));

    const auto call = body.alloca(sizeof(BranchCall), alignof(BranchCall));
    body.store(call + offsetof(BranchCall, condition), value);
    body.store(call + offsetof(BranchCall, then_body),
               define_body(fmt::format("then_{}", id), op.then_ops));
    const auto otherwise = call + offsetof(BranchCall, else_body);
    if (op.else_ops.empty()) {
      body.store(otherwise, static_cast<JobEntry>(nullptr));
    } else {
      body.store(otherwise,
                 define_body(fmt::format("else_{}", id), op.else_ops));
    }
    body.call(m_builtin.branch, call);
  }

  void emit(jit::BodyBuilder &body, SIR::invocation_id id,
            const SIR::Loop &op) {
    const auto value = body.alloca(sizeof(bool), alignof(bool));
    const auto args = condition_arguments(body, value, op.condition);
    const auto call = body.alloca(sizeof(LoopCall), alignof(LoopCall));
    body.store(call + offsetof(LoopCall, condition), value);
    body.store(call + offsetof(LoopCall, test), define_thunk(id, op.to_bool));
    body.store(call + offsetof(LoopCall, test_arguments), args);
    body.store(call + offsetof(LoopCall, body),
               define_body(fmt::format("loop_{}", id), op.body));
    body.call(m_builtin.loop, call);
  }

  void emit_body(jit::BodyBuilder &body, span<const SIR::invocation_id> ops) {
    for (const auto id : ops) {
      std::visit([&](const auto &op) { emit(body, id, op); },
                 m_sir.invocations[id].value);
    }
  }

  void define_bind() {
    m_module.def("bind", [&](jit::BodyBuilder &body, jit::Pointer info) {
      const auto call = body.alloca(sizeof(BindCall), alignof(BindCall));
      body.store(call + offsetof(BindCall, info), info);
      body.store(call + offsetof(BindCall, matched), false);
      for (const auto &external : m_sir.externals) {
        body.store(call + offsetof(BindCall, name), external_name(external));
        body.store(call + offsetof(BindCall, destination),
                   resource(external.resource));
        body.call(m_builtin.bind, call);
      }
    });
  }

  void define_touch() {
    m_module.def("touch", [&](jit::BodyBuilder &body, jit::Pointer info) {
      const auto call = body.alloca(sizeof(TouchCall), alignof(TouchCall));
      body.store(call + offsetof(TouchCall, info), info);
      body.store(call + offsetof(TouchCall, matched), false);
      for (const auto &external : m_sir.externals) {
        body.store(call + offsetof(TouchCall, name), external_name(external));
        body.store(call + offsetof(TouchCall, slot),
                   handle(external.handle_slot));
        body.call(m_builtin.touch, call);
      }
    });
  }

  jit::Pointer external_name(const SIR::External &external) {
    return m_module.constant(external.name.c_str(), external.name.size() + 1,
                             alignof(char));
  }

  jit::Function define_entry(const SIR::Entry &entry,
                             span<const jit::Function> jobs) {
    const auto next = entry.index + 1 == m_sir.entries.size()
                          ? m_sir.cycle_start
                          : entry.index + 1;
    std::size_t max_dependencies = 0;
    for (const auto slot : entry.nodes) {
      max_dependencies =
          std::max(max_dependencies, m_sir.submits[slot].dependencies.size());
    }
    return m_module.def(
        fmt::format("entry_{}", entry.index), jit::Linkage::Internal,
        [&](jit::BodyBuilder &body, jit::Pointer runtime) {
          const auto handles = body.alloca(
              entry.nodes.size() * sizeof(JobHandle), alignof(JobHandle));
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
            const auto &submission = m_sir.submits[entry.nodes[i]];
            const auto current = handles + i * sizeof(JobHandle);
            body.store(acquire + offsetof(AcquireCall, result), current);
            body.call(m_builtin.acquire, acquire);

            std::size_t count = 0;
            for (const auto &[slot, source] : submission.dependencies) {
              auto prerequisite = handle(slot);
              if (source == SIR::DependencySource::CurrentSubmit) {
                const auto first = entry.nodes.begin();
                const auto end = first + i;
                const auto predecessor = std::lower_bound(first, end, slot);
                assert(predecessor != end && *predecessor == slot);
                prerequisite =
                    handles + (predecessor - first) * sizeof(JobHandle);
              }
              body.copy<JobHandle>(prerequisites + count++ * sizeof(JobHandle),
                                   prerequisite);
            }
            if (count != 0) {
              body.store(dependency + offsetof(AddDependenciesCall, job),
                         current);
              body.store(dependency + offsetof(AddDependenciesCall, count),
                         count);
              body.call(m_builtin.add_dependencies, dependency);
            }

            body.store(submit + offsetof(SubmitCall, job), current);
            body.store(submit + offsetof(SubmitCall, entry),
                       jobs[*submission.job]);
            body.call(m_builtin.submit, submit);
          }

          // Dependencies on earlier submits must see the stored handles until
          // this entire entry has been queued.
          for (std::size_t i = 0; i < entry.nodes.size(); ++i) {
            const auto &submission = m_sir.submits[entry.nodes[i]];
            for (auto slot : submission.publish_slots) {
              body.copy<JobHandle>(handle(slot),
                                   handles + i * sizeof(JobHandle));
            }
          }
          body.store(m_storage + m_memory.entry_offset, next);
        });
  }

  const SIR &m_sir;
  const MemoryPlan &m_memory;
  jit::Module m_module;
  jit::Pointer m_storage;
  Builtins m_builtin;
};

} // namespace

jit::Module codegen(const SIR &sir, const MemoryPlan &memory) {
  ZoneScopedN("flowlog::codegen");
  if (std::ranges::any_of(sir.invocations, [](const SIR::Invocation &op) {
        return std::holds_alternative<SIR::DeferredDefinition>(op.value);
      })) {
    throw std::runtime_error(
        "Flowlog codegen requires deferred device definitions to be materialized");
  }
  return Codegen(sir, memory).build();
}

} // namespace strobe::flowlog::compiler
