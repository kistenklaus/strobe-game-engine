#pragma once

#include "strobe/core/containers/vector.hpp"
#include "strobe/core/graph/graph.hpp"
#include "strobe/flowlog/intr/block.hpp"
#include "strobe/flowlog/intr/logical_model.hpp"
#include "strobe/flowlog/intr/memory_location.hpp"
#include "strobe/flowlog/intr/operation.hpp"

namespace strobe::flowlog::compiler {

struct OpNode {
  intr::Operation *operation;
  Vector<intr::MemoryLocation *> accesses{};
  intr::Block *block = nullptr;
  bool lazy : 1 = false;
};

// An empty list denotes a same-submit edge.
using CarriedLocations = Vector<intr::MemoryLocation *>;

struct DiscardedConflict {
  NodeId source;
  NodeId target;
  const intr::MemoryLocation *location;
};

struct OpModel {
  Graph<OpNode, CarriedLocations> submit;
  Graph<OpNode> init;
  Graph<OpNode> shutdown;

  Vector<intr::MemoryLocation *> locations;
  Vector<bool> discarded_at_boundary{}; // Indexed by logical location.
  Vector<DiscardedConflict> discarded_conflicts{}; // Uses submit node IDs.
};

OpModel build_op_model(intr::LogicalModel *logic);

} // namespace strobe::flowlog::compiler
