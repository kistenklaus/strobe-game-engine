#pragma once

#include "strobe/core/logic/variable.hpp"
#include "strobe/flowlog/meta/detail/concepts.hpp"
#include <type_traits>

namespace strobe::flowlog::meta {

namespace detail {
class ExtractAny;
}

class Model;

template <typename E> class Any {
public:
  friend class Model;
  friend class detail::ExtractAny;
  using tag = detail::any_tag;
  using entity_type = std::remove_cvref_t<E>;

private:
  Any(logic::Variable var) noexcept : m_variable(var) {}
  logic::Variable m_variable;
};

namespace detail {
class ExtractAny {
public:
  template <typename E>
  static logic::Variable extract_var(Any<E> any) noexcept {
    return any.m_variable;
  }
};
} // namespace detail

} // namespace strobe::flowlog::meta
