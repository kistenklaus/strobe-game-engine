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
    m_object = flowlog::clone(o.m_object);
    return *this;
  }

  intr::MemoryLocation *_location() const noexcept {
    return m_object._location();
  }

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
    if (m_object.storage() == intr::Storage::Automatic) {
      m_object = (*this + rhs).m_object;
    } else {
      flowlog::op([](runtime_type &lhs,
                     const runtime_type &rhs) noexcept { lhs += rhs; },
                  m_object, rhs.m_object);
    }
    return *this;
  }

  integral &operator-=(const integral &rhs) noexcept {
    if (m_object.storage() == intr::Storage::Automatic) {
      m_object = (*this - rhs).m_object;
    } else {
      flowlog::op([](runtime_type &lhs,
                     const runtime_type &rhs) noexcept { lhs -= rhs; },
                  m_object, rhs.m_object);
    }
    return *this;
  }

  integral &operator*=(const integral &rhs) noexcept {
    if (m_object.storage() == intr::Storage::Automatic) {
      m_object = (*this * rhs).m_object;
    } else {
      flowlog::op([](runtime_type &lhs,
                     const runtime_type &rhs) noexcept { lhs *= rhs; },
                  m_object, rhs.m_object);
    }
    return *this;
  }

  integral &operator/=(const integral &rhs) noexcept {
    if (m_object.storage() == intr::Storage::Automatic) {
      m_object = (*this / rhs).m_object;
    } else {
      flowlog::op([](runtime_type &lhs,
                     const runtime_type &rhs) noexcept { lhs /= rhs; },
                  m_object, rhs.m_object);
    }
    return *this;
  }

  integral &operator%=(const integral &rhs) noexcept {
    if (m_object.storage() == intr::Storage::Automatic) {
      m_object = (*this % rhs).m_object;
    } else {
      flowlog::op([](runtime_type &lhs,
                     const runtime_type &rhs) noexcept { lhs %= rhs; },
                  m_object, rhs.m_object);
    }
    return *this;
  }

  integral &operator&=(const integral &rhs) noexcept {
    if (m_object.storage() == intr::Storage::Automatic) {
      m_object = (*this & rhs).m_object;
    } else {
      flowlog::op([](runtime_type &lhs,
                     const runtime_type &rhs) noexcept { lhs &= rhs; },
                  m_object, rhs.m_object);
    }
    return *this;
  }

  integral &operator|=(const integral &rhs) noexcept {
    if (m_object.storage() == intr::Storage::Automatic) {
      m_object = (*this | rhs).m_object;
    } else {
      flowlog::op([](runtime_type &lhs,
                     const runtime_type &rhs) noexcept { lhs |= rhs; },
                  m_object, rhs.m_object);
    }
    return *this;
  }

  integral &operator^=(const integral &rhs) noexcept {
    if (m_object.storage() == intr::Storage::Automatic) {
      m_object = (*this ^ rhs).m_object;
    } else {
      flowlog::op([](runtime_type &lhs,
                     const runtime_type &rhs) noexcept { lhs ^= rhs; },
                  m_object, rhs.m_object);
    }
    return *this;
  }

  integral &operator<<=(const integral &rhs) noexcept {
    if (m_object.storage() == intr::Storage::Automatic) {
      m_object = (*this << rhs).m_object;
    } else {
      flowlog::op([](runtime_type &lhs,
                     const runtime_type &rhs) noexcept { lhs <<= rhs; },
                  m_object, rhs.m_object);
    }
    return *this;
  }

  integral &operator>>=(const integral &rhs) noexcept {
    if (m_object.storage() == intr::Storage::Automatic) {
      m_object = (*this >> rhs).m_object;
    } else {
      flowlog::op([](runtime_type &lhs,
                     const runtime_type &rhs) noexcept { lhs >>= rhs; },
                  m_object, rhs.m_object);
    }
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

using int64_t = detail::integral<int64_t>;
using int32_t = detail::integral<int32_t>;
using int16_t = detail::integral<int16_t>;
using int8_t = detail::integral<int8_t>;

using uint64_t = detail::integral<uint64_t>;
using uint32_t = detail::integral<uint32_t>;
using uint16_t = detail::integral<uint16_t>;
using uint8_t = detail::integral<uint8_t>;

} // namespace strobe::flowlog
