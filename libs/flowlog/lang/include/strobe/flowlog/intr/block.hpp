#pragma once

#include "strobe/flowlog/entity.hpp"
#include <cstddef>

namespace strobe::flowlog::intr {

class Block : public Entity {
public:
  explicit Block(size_t index, bool weak = false) noexcept
      : index(index), weak(weak) {}

  size_t index;
  bool weak = false;
};

} // namespace strobe::flowlog::intr
