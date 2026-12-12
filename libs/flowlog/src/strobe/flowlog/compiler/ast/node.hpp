#pragma once

#include "strobe/flowlog/compiler/ast/block.hpp"
#include "strobe/flowlog/compiler/ast/branch.hpp"
#include "strobe/flowlog/compiler/ast/instruction.hpp"
#include "strobe/flowlog/compiler/ast/intrinsic.hpp"
#include "strobe/flowlog/compiler/ast/loop.hpp"
#include <cassert>
#include <variant>

namespace strobe::flowlog::ast {

enum class NodeKind {
  Block,
  Branch,
  Loop,
  Instruction,
  Intrinsic,
};

class Node {
public:
  explicit Node(Block *block) noexcept : m_repr(block) {}
  explicit Node(Branch *branch) noexcept : m_repr(branch) {}
  explicit Node(Loop *loop) noexcept : m_repr(loop) {}
  explicit Node(Instruction *instruction) noexcept : m_repr(instruction) {}
  explicit Node(Intrinsic *intrinsic) noexcept : m_repr(intrinsic) {}

  NodeKind kind() const noexcept {
    return static_cast<NodeKind>(m_repr.index());
  }

  Block *block() const noexcept {
    assert(kind() == NodeKind::Block);
    return std::get<Block *>(m_repr);
  }

  Branch *branch() const noexcept {
    assert(kind() == NodeKind::Branch);
    return std::get<Branch *>(m_repr);
  }

  Loop *loop() const noexcept {
    assert(kind() == NodeKind::Loop);
    return std::get<Loop *>(m_repr);
  }

  Instruction *instruction() const noexcept {
    assert(kind() == NodeKind::Instruction);
    return std::get<Instruction *>(m_repr);
  }

  Intrinsic *intrinsic() const noexcept {
    assert(kind() == NodeKind::Intrinsic);
    return std::get<Intrinsic *>(m_repr);
  }

private:
  // The alternatives follow the order of NodeKind.
  using Repr = std::variant<Block *, Branch *, Loop *, Instruction *, Intrinsic *>;
  Repr m_repr;
};

} // namespace strobe::flowlog::ast
