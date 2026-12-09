#pragma once

#include "strobe/core/containers/span.hpp"
#include "strobe/core/containers/vector.hpp"
#include <utility>

namespace strobe::flowlog::ast {

class Node;

class Block {
public:
  explicit Block(Vector<Node *> nodes) noexcept : m_nodes(std::move(nodes)) {}

  span<Node *const> nodes() const noexcept { return m_nodes; }

private:
  Vector<Node *> m_nodes;
};

} // namespace strobe::flowlog::ast
