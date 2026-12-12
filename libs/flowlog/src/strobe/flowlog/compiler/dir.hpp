#pragma once

#include "strobe/core/containers/vector.hpp"
#include "strobe/core/graph/graph.hpp"
#include "strobe/flowlog/compiler/oir.hpp"
#include <cstdint>

namespace strobe::flowlog::compiler {

struct DIR {
  struct Operation {
    std::uint32_t segment;
    std::uint32_t index;
  };

  enum class DependencyKind {
    Value,    // A definition supplies a value that the target may read.
    Ordering, // An access hazard requires ordering without passing a value.
  };

  struct Dependency {
    const ast::Location *location;
    DependencyKind kind;
  };

  struct InterSubmitDependency {
    NodeId source; // Operation in the previous logical submit.
    NodeId target; // Operation in the current logical submit.
    Dependency dependency;
  };

  OIR oir;

  // One node per outer operation in recording order. Structured bodies stay
  // within the OIR operation. An operation's segment is its task candidate.
  // Device markers keep their positions and have empty host effects.
  // Same-submit dependencies point forward in recording order.
  Graph<Operation, Dependency> same_submit;
  Vector<InterSubmitDependency> inter_submit;
  Vector<bool> discarded_at_boundary{}; // Indexed by logical location.
};

} // namespace strobe::flowlog::compiler
