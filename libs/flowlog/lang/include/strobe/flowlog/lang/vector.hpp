#pragma once

#include "strobe/core/containers/vector.hpp"
#include "strobe/flowlog/flowlog.hpp"

namespace strobe::flowlog {

template <typename T> class vector {
public:
  vector(Object<Vector<T>> obj) noexcept
      : m_object(obj), m_temporal(obj.storage() == intr::Storage::Static) {}

  vector()
      : m_object(
            flowlog::static_op([]() noexcept -> Vector<T> { return {}; })) {}
  vector(const vector &o) noexcept : m_object(o.m_object, false) {}
  // vector(vector& o) noexcept {
  //
  // }

  ~vector() noexcept {
    if (!m_temporal) {
      flowlog::discard(m_object);
    }
  }

private:
  Object<Vector<T>> m_object;
  bool m_temporal = false;
};

} // namespace strobe::flowlog
