#pragma once

#include <compare>
#include <cstdint>

namespace strobe::logic {

class Variable;

namespace detail {
[[nodiscard]] Variable make_variable(uint64_t) noexcept;
[[nodiscard]] uint64_t get_id(Variable) noexcept;
} // namespace detail

class Variable {
public:
  friend Variable detail::make_variable(uint64_t) noexcept;
  friend uint64_t detail::get_id(Variable) noexcept;

  friend std::strong_ordering operator<=>(const Variable &lhs,
                          const Variable &rhs) noexcept = default;

private:
  explicit Variable(uint64_t id) noexcept : m_id(id) {}
  uint64_t m_id;
};

namespace detail {
inline Variable make_variable(uint64_t id) noexcept { return Variable{id}; }
inline uint64_t get_id(Variable var) noexcept { return var.m_id; }
} // namespace detail

} // namespace strobe::logic
