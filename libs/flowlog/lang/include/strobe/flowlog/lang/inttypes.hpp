#pragma once

#include "strobe/flowlog/flowlog.hpp"
#include "strobe/flowlog/lang/boolean.hpp"
#include <concepts>
#include <cstdint>

namespace strobe::flowlog {

namespace detail {

template <std::integral I> class integral {
public:
  using runtime_type = I;

  integral(runtime_type v) noexcept : m_object(v) {}
  integral(Object<runtime_type> obj) noexcept : m_object(obj) {}

  integral(const integral &o) noexcept : m_object(flowlog::clone(o.m_object)) {}
  integral &operator=(const integral &o) noexcept {
    if (this == &o) {
      return *this;
    }
    flowlog::op(
        [](runtime_type &lhs, const runtime_type &rhs) noexcept { lhs = rhs; },
        m_object, o.m_object);
    return *this;
  }

  explicit operator Object<runtime_type>() noexcept { return m_object; }

  frontend::location _location() const noexcept { return m_object._location(); }

  friend boolean operator==(const integral &lhs, const integral &rhs) noexcept {
    return flowlog::op(
        [](const runtime_type &lhs, const runtime_type &rhs) noexcept {
          return lhs == rhs;
        },
        lhs.m_object, rhs.m_object);
  }

  friend boolean operator!=(const integral &lhs, const integral &rhs) noexcept {
    return flowlog::op(
        [](const runtime_type &lhs, const runtime_type &rhs) noexcept {
          return lhs != rhs;
        },
        lhs.m_object, rhs.m_object);
  }

  friend boolean operator<(const integral &lhs, const integral &rhs) noexcept {
    return flowlog::op(
        [](const runtime_type &lhs, const runtime_type &rhs) noexcept {
          return lhs < rhs;
        },
        lhs.m_object, rhs.m_object);
  }

  friend boolean operator<=(const integral &lhs, const integral &rhs) noexcept {
    return flowlog::op(
        [](const runtime_type &lhs, const runtime_type &rhs) noexcept {
          return lhs <= rhs;
        },
        lhs.m_object, rhs.m_object);
  }

  friend boolean operator>(const integral &lhs, const integral &rhs) noexcept {
    return flowlog::op(
        [](const runtime_type &lhs, const runtime_type &rhs) noexcept {
          return lhs > rhs;
        },
        lhs.m_object, rhs.m_object);
  }

  friend boolean operator>=(const integral &lhs, const integral &rhs) noexcept {
    return flowlog::op(
        [](const runtime_type &lhs, const runtime_type &rhs) noexcept {
          return lhs >= rhs;
        },
        lhs.m_object, rhs.m_object);
  }

  friend integral operator+(const integral &lhs, const integral &rhs) noexcept {
    return flowlog::op(
        [](const runtime_type &lhs, const runtime_type &rhs) noexcept
            -> runtime_type { return lhs + rhs; },
        lhs.m_object, rhs.m_object);
  }
  friend integral operator-(const integral &lhs, const integral &rhs) noexcept {
    return flowlog::op(
        [](const runtime_type &lhs, const runtime_type &rhs) noexcept
            -> runtime_type { return lhs - rhs; },
        lhs.m_object, rhs.m_object);
  }

  integral operator-() const noexcept {
    return flowlog::op(
        [](const runtime_type &v) noexcept -> runtime_type { return -v; },
        m_object);
  }

  integral operator+() const noexcept { return flowlog::clone(m_object); }

  friend integral operator*(const integral &lhs, const integral &rhs) noexcept {
    return flowlog::op(
        [](const runtime_type &lhs, const runtime_type &rhs) noexcept
            -> runtime_type { return lhs * rhs; },
        lhs.m_object, rhs.m_object);
  }

  friend integral operator/(const integral &lhs, const integral &rhs) noexcept {
    return flowlog::op(
        [](const runtime_type &lhs, const runtime_type &rhs) noexcept
            -> runtime_type { return lhs / rhs; },
        lhs.m_object, rhs.m_object);
  }

  friend integral operator%(const integral &lhs, const integral &rhs) noexcept {
    return flowlog::op(
        [](const runtime_type &lhs, const runtime_type &rhs) noexcept
            -> runtime_type { return lhs % rhs; },
        lhs.m_object, rhs.m_object);
  }

  friend integral operator&(const integral &lhs, const integral &rhs) noexcept {
    return flowlog::op(
        [](const runtime_type &lhs, const runtime_type &rhs) noexcept {
          return lhs & rhs;
        },
        lhs.m_object, rhs.m_object);
  }

  friend integral operator|(const integral &lhs, const integral &rhs) noexcept {
    return flowlog::op(
        [](const runtime_type &lhs, const runtime_type &rhs) noexcept {
          return lhs | rhs;
        },
        lhs.m_object, rhs.m_object);
  }

  friend integral operator^(const integral &lhs, const integral &rhs) noexcept {
    return flowlog::op(
        [](const runtime_type &lhs, const runtime_type &rhs) noexcept {
          return lhs ^ rhs;
        },
        lhs.m_object, rhs.m_object);
  }

  friend integral operator<<(const integral &lhs,
                             const integral &rhs) noexcept {
    return flowlog::op(
        [](const runtime_type &lhs, const runtime_type &rhs) noexcept {
          return lhs << rhs;
        },
        lhs.m_object, rhs.m_object);
  }

  friend integral operator>>(const integral &lhs,
                             const integral &rhs) noexcept {
    return flowlog::op(
        [](const runtime_type &lhs, const runtime_type &rhs) noexcept {
          return lhs >> rhs;
        },
        lhs.m_object, rhs.m_object);
  }

  integral operator~() const noexcept {
    return flowlog::op([](const runtime_type &v) noexcept { return ~v; },
                       m_object);
  }

  integral &operator+=(const integral &rhs) noexcept {
    flowlog::op(
        [](runtime_type &lhs, const runtime_type &rhs) noexcept { lhs += rhs; },
        m_object, rhs.m_object);
    return *this;
  }

  integral &operator-=(const integral &rhs) noexcept {
    flowlog::op(
        [](runtime_type &lhs, const runtime_type &rhs) noexcept { lhs -= rhs; },
        m_object, rhs.m_object);
    return *this;
  }

  integral &operator*=(const integral &rhs) noexcept {
    flowlog::op(
        [](runtime_type &lhs, const runtime_type &rhs) noexcept { lhs *= rhs; },
        m_object, rhs.m_object);
    return *this;
  }

  integral &operator/=(const integral &rhs) noexcept {
    flowlog::op(
        [](runtime_type &lhs, const runtime_type &rhs) noexcept { lhs /= rhs; },
        m_object, rhs.m_object);
    return *this;
  }

  integral &operator%=(const integral &rhs) noexcept {
    flowlog::op(
        [](runtime_type &lhs, const runtime_type &rhs) noexcept { lhs %= rhs; },
        m_object, rhs.m_object);
    return *this;
  }

  integral &operator&=(const integral &rhs) noexcept {
    flowlog::op(
        [](runtime_type &lhs, const runtime_type &rhs) noexcept { lhs &= rhs; },
        m_object, rhs.m_object);
    return *this;
  }

  integral &operator|=(const integral &rhs) noexcept {
    flowlog::op(
        [](runtime_type &lhs, const runtime_type &rhs) noexcept { lhs |= rhs; },
        m_object, rhs.m_object);
    return *this;
  }

  integral &operator^=(const integral &rhs) noexcept {
    flowlog::op(
        [](runtime_type &lhs, const runtime_type &rhs) noexcept { lhs ^= rhs; },
        m_object, rhs.m_object);
    return *this;
  }

  integral &operator<<=(const integral &rhs) noexcept {
    flowlog::op([](runtime_type &lhs,
                   const runtime_type &rhs) noexcept { lhs <<= rhs; },
                m_object, rhs.m_object);
    return *this;
  }

  integral &operator>>=(const integral &rhs) noexcept {
    flowlog::op([](runtime_type &lhs,
                   const runtime_type &rhs) noexcept { lhs >>= rhs; },
                m_object, rhs.m_object);
    return *this;
  }

  integral &operator++() noexcept {
    flowlog::op([](runtime_type &v) noexcept { v++; }, m_object);
    return *this;
  }

  integral operator++(int) noexcept {
    integral o{flowlog::clone(m_object)};
    this->operator++();
    return o;
  }

  integral &operator--() noexcept {
    flowlog::op([](runtime_type &v) noexcept { --v; }, m_object);
    return *this;
  }

  integral operator--(int) noexcept {
    integral o{flowlog::clone(m_object)};
    this->operator--();
    return o;
  }

private:
  Object<runtime_type> m_object;
};

} // namespace detail

using i64 = detail::integral<int64_t>;
using i32 = detail::integral<int32_t>;
using i16 = detail::integral<int16_t>;
using i8 = detail::integral<int8_t>;

using u64 = detail::integral<uint64_t>;
using u32 = detail::integral<uint32_t>;
using u16 = detail::integral<uint16_t>;
using u8 = detail::integral<uint8_t>;

} // namespace strobe::flowlog
