#pragma once

#include "strobe/flowlog/compiler/ast/block.hpp"
#include "strobe/flowlog/compiler/ast/location.hpp"

namespace strobe::flowlog::ast {

class Branch {
public:
  Branch(Location *condition, Block *then_block, Block *else_block) noexcept
      : m_condition(condition), m_then(then_block), m_else(else_block) {}

  Location *condition() const noexcept { return m_condition; }
  Block *then_block() const noexcept { return m_then; }
  Block *else_block() const noexcept { return m_else; }

private:
  Location *m_condition;
  Block *m_then;
  Block *m_else;
};

} // namespace strobe::flowlog::ast
