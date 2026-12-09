#pragma once

#include "strobe/core/memory/monotonic_pool_allocator.hpp"
#include "strobe/flowlog/compiler/ast/literal.hpp"
#include "strobe/flowlog/compiler/ast/location.hpp"
#include "strobe/flowlog/compiler/ast/node.hpp"
#include <memory>
#include <utility>

namespace strobe::flowlog::ast {

using LocationPool = MonotonicPoolResource<sizeof(Location), alignof(Location)>;
using LiteralPool = MonotonicPoolResource<sizeof(Literal), alignof(Literal)>;
using InstructionPool =
    MonotonicPoolResource<sizeof(Instruction), alignof(Instruction)>;
using BranchPool = MonotonicPoolResource<sizeof(Branch), alignof(Branch)>;
using LoopPool = MonotonicPoolResource<sizeof(Loop), alignof(Loop)>;
using BlockPool = MonotonicPoolResource<sizeof(Block), alignof(Block)>;
using NodePool = MonotonicPoolResource<sizeof(Node), alignof(Node)>;

class Arena {
public:
  ~Arena() {
    for (Block *block : m_blocks) {
      std::destroy_at(block);
    }
  }

  Block *make_block(Vector<Node *> nodes) {
    auto *block = static_cast<Block *>(m_block_pool.allocate());
    m_blocks.push_back(block);
    return std::construct_at(block, std::move(nodes));
  }

  Branch *make_branch(Location *condition, Block *then_block,
                      Block *else_block) {
    return std::construct_at(static_cast<Branch *>(m_branch_pool.allocate()),
                             condition, then_block, else_block);
  }

  Loop *make_loop(Location *condition, Block *body) {
    return std::construct_at(static_cast<Loop *>(m_loop_pool.allocate()),
                             condition, body);
  }

  template <typename T> Node *make_node(T *value) {
    return std::construct_at(static_cast<Node *>(m_node_pool.allocate()),
                             value);
  }

private:
  BlockPool m_block_pool;
  BranchPool m_branch_pool;
  LoopPool m_loop_pool;
  NodePool m_node_pool;
  Vector<Block *> m_blocks;
};

} // namespace strobe::flowlog::ast
