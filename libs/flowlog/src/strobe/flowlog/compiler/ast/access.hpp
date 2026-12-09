#pragma once

#include <cstdint>
#include <type_traits>

namespace strobe::flowlog::ast {

enum class Access : uint32_t {
  Constructs = 1 << 0,
  Destructs = 1 << 1,
  Discards = 1 << 2,
  Read = 1 << 3,
  Write = 1 << 4,
};

[[nodiscard]] constexpr Access operator|(Access lhs, Access rhs) noexcept {
  return static_cast<Access>(static_cast<std::underlying_type_t<Access>>(lhs) |
                             static_cast<std::underlying_type_t<Access>>(rhs));
}

[[nodiscard]] constexpr Access operator&(Access lhs, Access rhs) noexcept {
  return static_cast<Access>(static_cast<std::underlying_type_t<Access>>(lhs) &
                             static_cast<std::underlying_type_t<Access>>(rhs));
}

[[nodiscard]] constexpr Access operator^(Access lhs, Access rhs) noexcept {
  return static_cast<Access>(static_cast<std::underlying_type_t<Access>>(lhs) ^
                             static_cast<std::underlying_type_t<Access>>(rhs));
}

[[nodiscard]] constexpr Access operator~(Access value) noexcept {
  return static_cast<Access>(
      ~static_cast<std::underlying_type_t<Access>>(value));
}

constexpr Access &operator|=(Access &lhs, Access rhs) noexcept {
  lhs = lhs | rhs;
  return lhs;
}

constexpr Access &operator&=(Access &lhs, Access rhs) noexcept {
  lhs = lhs & rhs;
  return lhs;
}

constexpr Access &operator^=(Access &lhs, Access rhs) noexcept {
  lhs = lhs ^ rhs;
  return lhs;
}

[[nodiscard]] constexpr bool
operator==(Access lhs, std::underlying_type_t<Access> rhs) noexcept {
  return static_cast<std::underlying_type_t<Access>>(lhs) == rhs;
}

[[nodiscard]] constexpr bool
operator!=(Access lhs, std::underlying_type_t<Access> rhs) noexcept {
  return static_cast<std::underlying_type_t<Access>>(lhs) != rhs;
}

[[nodiscard]] constexpr bool operator==(std::underlying_type_t<Access> lhs,
                                        Access rhs) noexcept {
  return lhs == static_cast<std::underlying_type_t<Access>>(rhs);
}

[[nodiscard]] constexpr bool operator!=(std::underlying_type_t<Access> lhs,
                                        Access rhs) noexcept {
  return lhs != static_cast<std::underlying_type_t<Access>>(rhs);
}

} // namespace strobe::flowlog::ast
