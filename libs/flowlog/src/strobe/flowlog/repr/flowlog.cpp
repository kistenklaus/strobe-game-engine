#include "strobe/flowlog/repr/flowlog.hpp"
#include "strobe/core/memory/box.hpp"
#include "strobe/flowlog/repr/codegen.hpp"
#include "strobe/flowlog/repr/entry_model.hpp"
#include "strobe/flowlog/repr/logical_model.hpp"
#include "strobe/flowlog/repr/memory_plan.hpp"
#include "strobe/flowlog/repr/op_model.hpp"
#include "strobe/flowlog/repr/task_model.hpp"
#include <cassert>
#include <stdexcept>

namespace strobe::flowlog::repr::intr {

static thread_local Box<LogicalModel> m_context;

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

jit::Dylib end_ctx(std::uint32_t pipeline_depth) {
  if (pipeline_depth == 0) {
    throw std::invalid_argument("Flowlog pipeline depth must be positive");
  }
  auto *context = ctx();
  context->finalize();
  auto task_model =
      compiler::build_task_model(compiler::build_op_model(context));
  compiler::coalesce_tasks(task_model);

  const auto entry_model =
      compiler::build_entry_model(task_model, pipeline_depth);
  const auto memory_plan = compiler::plan_memory(entry_model);
  auto module = compiler::codegen(entry_model, memory_plan);
  return module.compile();
}

} // namespace strobe::flowlog::repr::intr

namespace strobe::flowlog::repr {

void begin() { intr::begin_ctx(); }

void fork() noexcept { intr::task_fork(); }

jit::Dylib end(Options options) {
  return intr::end_ctx(options.pipeline_depth);
}

} // namespace strobe::flowlog::repr
