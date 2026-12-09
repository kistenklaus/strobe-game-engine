#pragma once

#include "strobe/flowlog/meta/entity.hpp"
#include "strobe/jit/jit.hpp"
#include <cstddef>
#include <optional>
#include <string>

namespace strobe::flowlog::repr::intr {

enum class Storage {
  Automatic,
  Static,
};

class MemoryLocation : public meta::Entity {
public:
  explicit MemoryLocation(size_t index, size_t size, size_t align,
                          std::string_view name = {}) noexcept
      : index(index), size(size), align(align), name(name) {}

  size_t index;
  size_t size;
  size_t align;

  std::string name;
  bool external = false;
  Storage storage = Storage::Automatic;

  std::optional<jit::FnCapture> destructor = std::nullopt;
};

}; // namespace strobe::flowlog::repr::intr
