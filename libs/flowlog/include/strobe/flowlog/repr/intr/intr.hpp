#pragma once

#include "strobe/flowlog/repr/intr/operation.hpp"
#include "strobe/jit/dylib.hpp"
#include "strobe/jit/jit.hpp"
#include <cstdint>

namespace strobe::flowlog::repr::intr {

void begin_ctx();

[[nodiscard]] Operation *emit_op(jit::FnCapture fn) noexcept;
[[nodiscard]] Operation *emit_noop() noexcept;
void mark_static(Operation *op) noexcept;

void reads_memory(Operation *op, MemoryLocation *loc) noexcept;
void writes_memory(Operation *op, MemoryLocation *loc) noexcept;
void constructs_memory(Operation *op, MemoryLocation *loc) noexcept;
void modifies_memory(Operation *op, MemoryLocation *loc) noexcept;
void serializes_memory(Operation *op, MemoryLocation *loc) noexcept;

[[nodiscard]] MemoryLocation *make_memory(size_t size, size_t align,
                                          std::string_view name = {}) noexcept;
void mark_external(MemoryLocation *loc) noexcept;
void discard(MemoryLocation *loc) noexcept;

void task_fork(bool weak = false) noexcept;

jit::Dylib end_ctx(std::uint32_t pipeline_depth);

} // namespace strobe::flowlog::repr::intr
