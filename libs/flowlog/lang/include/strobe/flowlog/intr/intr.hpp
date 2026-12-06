#pragma once
#include "strobe/flowlog/intr/context.hpp"
#include "strobe/jit/dylib.hpp"
#include "strobe/jit/jit.hpp"

namespace strobe::flowlog::intr {

void begin_ctx();

[[nodiscard]] Context *ctx() noexcept;

[[nodiscard]] Operation *emit_op(jit::FnCapture fn) noexcept;
[[nodiscard]] Operation *emit_noop() noexcept;

void reads_memory(Operation *op, MemoryLocation *loc) noexcept;
void writes_memory(Operation *op, MemoryLocation *loc) noexcept;
void modifies_memory(Operation *op, MemoryLocation *loc) noexcept;

[[nodiscard]] MemoryLocation *make_memory(size_t size, size_t align,
                                          std::string_view name = {}) noexcept;

void task_fork(bool weak = false) noexcept;

[[nodiscard]] MemoryLocation *make_const_memory(span<const std::byte> data,
                                                size_t align);

template <typename T>
[[nodiscard]] MemoryLocation *make_memory_from_const(T value) noexcept {

  MemoryLocation *const_memory = make_const_memory(
      span{reinterpret_cast<const std::byte *>(&value), sizeof(T)}, alignof(T));
  MemoryLocation *memory = make_memory(const_memory->size, const_memory->align);
  Operation *op = emit_op(jit::capture([](void *arg) noexcept {
    void **argv = static_cast<void **>(arg);
    const void *const_value = argv[1];
    void *dst = argv[0];
    std::memcpy(dst, const_value, sizeof(T));
  }));
  op->tag = OperationTag::LifetimeBegin;
  memory->begin = op;
  op->arguments.push_back(memory);
  writes_memory(op, memory);
  op->arguments.push_back(const_memory);
  reads_memory(op, const_memory);
  return memory;
}

jit::Dylib end_ctx();

} // namespace strobe::flowlog::intr
