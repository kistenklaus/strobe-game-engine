#pragma once

#include "strobe/flowlog/entity.hpp"
#include "strobe/jit/jit.hpp"
#include <cstddef>
#include <optional>
#include <string>

namespace strobe::flowlog::intr {

class Operation;

class MemoryLocation : public Entity {
public:
  explicit MemoryLocation(size_t index, size_t size, size_t align,
                          std::string_view name = {}) noexcept
      : index(index), size(size), align(align), name(name) {}

  size_t index;
  size_t size;
  size_t align;

  std::string name;
  bool external = false;

  std::optional<jit::FnCapture> destructor = std::nullopt;
  Operation* begin = nullptr;
  Operation* end = nullptr;
};

}; // namespace strobe::flowlog::intr
