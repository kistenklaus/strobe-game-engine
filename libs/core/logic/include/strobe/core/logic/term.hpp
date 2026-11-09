#pragma once

#include "strobe/core/logic/constant.hpp"
#include "strobe/core/logic/variable.hpp"
#include <variant>
#include <compare>

namespace strobe::logic {

class Term {
public:
  using Repr = std::variant<Constant, Variable>;
  Term(Repr repr) noexcept : m_repr(repr) {}

  [[nodiscard]] bool isConstant() const noexcept {
    return std::holds_alternative<Constant>(m_repr);
  }
  [[nodiscard]] bool isVariable() const noexcept {
    return std::holds_alternative<Variable>(m_repr);
  }

  [[nodiscard]] Constant constant() const noexcept {
    return std::get<Constant>(m_repr);
  }
  [[nodiscard]] Variable variable() const noexcept {
    return std::get<Variable>(m_repr);
  }

private:
  Repr m_repr;
};

} // namespace strobe::logic
