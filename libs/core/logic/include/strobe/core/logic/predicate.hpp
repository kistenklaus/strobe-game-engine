#pragma once

#include <compare>
#include <cstdint>

namespace strobe::logic {

class Predicate;

namespace detail {
[[nodiscard]] Predicate make_predicate(uint64_t id) noexcept;
[[nodiscard]] uint64_t get_id(Predicate) noexcept;
} // namespace detail

class Predicate {
public:
  friend Predicate detail::make_predicate(uint64_t) noexcept;
  friend uint64_t detail::get_id(Predicate) noexcept;

  friend std::strong_ordering
  operator<=>(const Predicate &lhs, const Predicate &rhs) noexcept = default;

private:
  explicit Predicate(uint64_t id) noexcept : m_id(id) {}
  uint64_t m_id;
};

namespace detail {
inline Predicate make_predicate(uint64_t id) noexcept { return Predicate{id}; }
inline uint64_t get_id(Predicate p) noexcept { return p.m_id; }
} // namespace detail

} // namespace strobe::logic
