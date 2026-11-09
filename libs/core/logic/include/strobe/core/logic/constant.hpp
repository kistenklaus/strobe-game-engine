#pragma once

#include <cstdint>
#include <compare>

namespace strobe::logic {

struct Constant;

namespace detail {
[[nodiscard]] Constant make_constant(uint64_t id) noexcept;
[[nodiscard]] uint64_t get_id(Constant) noexcept;
} // namespace detail

struct Constant {
public:
  friend Constant detail::make_constant(uint64_t) noexcept;
  friend uint64_t detail::get_id(Constant) noexcept;

  friend std::strong_ordering operator<=>(const Constant &lhs,
                          const Constant &rhs) noexcept = default;

private:
  Constant(uint64_t id) noexcept : m_id(id) {}
  uint64_t m_id;
};

namespace detail {
inline Constant make_constant(uint64_t id) noexcept { return Constant{id}; }
inline uint64_t get_id(Constant c) noexcept { return c.m_id; }
} // namespace detail

} // namespace strobe::logic
