#pragma once

#include "strobe/core/containers/span.hpp"
#include "strobe/core/containers/vector.hpp"
#include "strobe/flowlog/entity.hpp"

namespace strobe::flowlog {

class Constant : public Entity {
public:
  explicit Constant(span<const std::byte> data) noexcept : data(data) {}
  Vector<std::byte> data;
};

} // namespace strobe::flowlog
