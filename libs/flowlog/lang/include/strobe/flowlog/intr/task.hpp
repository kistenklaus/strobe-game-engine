#pragma once

#include "strobe/flowlog/entity.hpp"
#include <cstddef>
namespace strobe::flowlog::intr {

class Task : public Entity {
  public:
  explicit Task() noexcept {}
};

} // namespace strobe::flowlog::intr
