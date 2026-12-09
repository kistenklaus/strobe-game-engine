#pragma once

#include "strobe/core/containers/vector.hpp"
#include "strobe/core/graph/graph.hpp"
#include "strobe/flowlog/compiler/lir.hpp"

namespace strobe::flowlog::compiler {

struct TIR {
  struct Task {
    Vector<LIR::Operation> operations;
  };

  Task init;
  // Node IDs are topological with respect to the same-submit edges.
  Graph<Task, LIR::Dependency> submit;
  Task shutdown;
  Vector<LIR::Location> locations;
};

} // namespace strobe::flowlog::compiler
