#pragma once

#include "strobe/core/containers/vector.hpp"
#include <cstddef>
#include <span>

namespace strobe::flowlog::ast {

class Literal {
public:
  explicit Literal(std::span<const std::byte> data) : m_data(data) {}

  std::span<const std::byte> data() const noexcept {
    return {m_data.data(), m_data.size()};
  }

private:
  Vector<std::byte> m_data;
};

} // namespace strobe::flowlog::ast
