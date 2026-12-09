#pragma once

#include "strobe/flowlog/compiler/ast/block.hpp"
#include "strobe/flowlog/compiler/ast/location.hpp"

namespace strobe::flowlog::ast {

class Loop {
public:
  Loop(Location *condition, Block *body) noexcept
      : m_condition(condition), m_body(body) {}

  Location *condition() const noexcept { return m_condition; }
  Block *body() const noexcept { return m_body; }

private:
  Location *m_condition;
  Block *m_body;
};

} // namespace strobe::flowlog::ast
