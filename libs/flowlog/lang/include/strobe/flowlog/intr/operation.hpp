#pragma once

#include "strobe/core/containers/vector.hpp"
#include "strobe/flowlog/entity.hpp"
#include "strobe/flowlog/intr/memory_location.hpp"
#include "strobe/jit/jit.hpp"
#include <optional>

namespace strobe::flowlog::intr {

using fnp = void (*)(void **argv) noexcept;

enum class OperationTag { None, LifetimeBegin, LifetimeEnd };

class Operation : public Entity {
public:
  explicit Operation(jit::FnCapture fn) noexcept : fn(fn) {}
  explicit Operation() noexcept : fn(std::nullopt) {}
  OperationTag tag = OperationTag::None;
  std::optional<jit::FnCapture> fn;
  Vector<MemoryLocation *> arguments;
  std::string name;
};

} // namespace strobe::flowlog::intr
