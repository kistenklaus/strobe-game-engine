#pragma once

#include "strobe/flowlog/intr/intr.hpp"
#include "strobe/flowlog/intr/memory_location.hpp"
#include <type_traits>

namespace strobe::flowlog {

template <typename T> class Object {
public:
  using runtime_type = T;
  explicit Object(intr::MemoryLocation *loc) noexcept : m_location(loc) {}

  Object(T const_value)
    requires(std::is_trivially_copyable_v<T> &&
             std::is_trivially_destructible_v<T>)
      : m_location(intr::make_memory_from_const(const_value)) {}

  intr::MemoryLocation *_location() noexcept { return m_location; };

  void _name(std::string_view name) noexcept { m_location->name = name; }

  std::string_view _name() const noexcept { return m_location->name; }

private:
  intr::MemoryLocation *m_location;
};

} // namespace strobe::flowlog
