#pragma once

#include "strobe/flowlog/meta/entity.hpp"
#include <cstddef>

namespace strobe::flowlog::repr::intr {

class Block : public meta::Entity {
public:
  explicit Block(size_t index, bool weak = false) noexcept
      : index(index), weak(weak) {}

  size_t index;
  bool weak = false;
};

} // namespace strobe::flowlog::repr::intr
