#pragma once

#include "strobe/flowlog/flowlog.hpp"

namespace strobe::flowlog {

class boolean {
public:
  using runtime_type = bool;

  boolean(bool v) noexcept : m_object(v) {}
  boolean(Object<bool> obj) noexcept : m_object(obj) {}
  explicit operator Object<bool>() const noexcept { return m_object; }

  frontend::location _location() const noexcept { return m_object._location(); }

  boolean(const boolean &o) noexcept : m_object(flowlog::clone(o.m_object)) {}
  boolean &operator=(const boolean &o) noexcept {
    if (this == &o) {
      return *this;
    }
    m_object = flowlog::clone(o.m_object);
    return *this;
  }

  boolean operator!() const noexcept {
    return flowlog::op([](const bool &v) { return !v; }, m_object);
  }
  boolean operator~() noexcept {
    return flowlog::op([](const bool &v) { return !v; }, m_object);
  }

  friend boolean operator&&(const boolean &lhs, const boolean &rhs) noexcept {
    return flowlog::op(
        [](const bool &lhs, const bool &rhs) noexcept -> bool {
          return lhs && rhs;
        },
        lhs.m_object, rhs.m_object);
  }
  friend boolean operator&(const boolean &lhs, const boolean &rhs) noexcept {
    return flowlog::op(
        [](const bool &lhs, const bool &rhs) noexcept -> bool {
          return lhs & rhs;
        },
        lhs.m_object, rhs.m_object);
  }
  boolean &operator&=(const boolean &rhs) noexcept {
    flowlog::op([](bool &lhs, const bool &rhs) noexcept { lhs &= rhs; },
                m_object, rhs.m_object);
    return *this;
  }

  friend boolean operator||(const boolean &lhs, const boolean &rhs) noexcept {
    return flowlog::op(
        [](const bool &lhs, const bool &rhs) noexcept -> bool {
          return lhs || rhs;
        },
        lhs.m_object, rhs.m_object);
  }

  friend boolean operator|(const boolean &lhs, const boolean &rhs) noexcept {
    return flowlog::op(
        [](const bool &lhs, const bool &rhs) noexcept -> bool {
          return lhs | rhs;
        },
        lhs.m_object, rhs.m_object);
  }

  boolean &operator|=(const boolean &rhs) noexcept {
    if (m_object.storage() == Storage::Auto) {
      m_object = (*this || rhs).m_object;
    } else {
      flowlog::op([](bool &lhs, const bool &rhs) { lhs |= rhs; }, m_object,
                  rhs.m_object);
    }
    return *this;
  }

  friend boolean operator==(const boolean &lhs, const boolean &rhs) noexcept {
    return flowlog::op(
        [](const bool &lhs, const bool &rhs) noexcept { return lhs == rhs; },
        lhs.m_object, rhs.m_object);
  }

  friend boolean operator!=(const boolean &lhs, const boolean &rhs) noexcept {
    return flowlog::op(
        [](const bool &lhs, const bool &rhs) noexcept { return lhs != rhs; },
        lhs.m_object, rhs.m_object);
  }

  template <typename T> Object<T> into() const noexcept {
    return flowlog::into<T>(m_object);
  }

private:
  Object<bool> m_object;
};

} // namespace strobe::flowlog
