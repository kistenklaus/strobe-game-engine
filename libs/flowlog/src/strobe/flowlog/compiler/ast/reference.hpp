#pragma once

#include "strobe/flowlog/compiler/ast/access.hpp"
#include "strobe/flowlog/compiler/ast/literal.hpp"
#include "strobe/flowlog/compiler/ast/location.hpp"
#include <cassert>
#include <variant>

namespace strobe::flowlog::ast {

enum class ReferenceKind {
  Location,
  Literal,
};

class Reference {
public:
  Reference(Location *location, Access access) noexcept
      : m_repr(location), m_access(access) {}

  Reference(Literal *literal, Access access) noexcept
      : m_repr(literal), m_access(access) {}

  ReferenceKind kind() const noexcept {
    return std::holds_alternative<Location *>(m_repr) ? ReferenceKind::Location
                                                       : ReferenceKind::Literal;
  }

  Location *location() const noexcept {
    assert(kind() == ReferenceKind::Location);
    return std::get<Location *>(m_repr);
  }

  Literal *literal() const noexcept {
    assert(kind() == ReferenceKind::Literal);
    return std::get<Literal *>(m_repr);
  }

  Access access() const noexcept { return m_access; }

private:
  using Repr = std::variant<Location *, Literal *>;
  Repr m_repr;
  Access m_access;
};

} // namespace strobe::flowlog::ast
