#pragma once

#include "strobe/core/containers/vector.hpp"
#include "strobe/flowlog/meta/entity.hpp"
#include "strobe/flowlog/repr/intr/memory_location.hpp"
#include "strobe/jit/jit.hpp"
#include <cstddef>
#include <optional>
#include <variant>

namespace strobe::flowlog::repr::intr {

using fnp = void (*)(void **argv) noexcept;


using OpArgument = std::variant<MemoryLocation *, Vector<std::byte>>;

class Operation : public meta::Entity {
public:
  explicit Operation(size_t index,
                     std::optional<jit::FnCapture> fn = std::nullopt) noexcept
      : index(index), fn(fn) {}

  size_t index;
  std::optional<jit::FnCapture> fn;
  Vector<OpArgument> arguments;
  MemoryLocation *returns = nullptr;
  MemoryLocation *discards = nullptr;

  std::string name;
};

} // namespace strobe::flowlog::repr::intr
