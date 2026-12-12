#pragma once

#include "strobe/core/containers/span.hpp"
#include "strobe/core/containers/vector.hpp"
#include "strobe/flowlog/compiler/dsl.hpp"
#include <variant>
#include <vector>

namespace strobe::flowlog::compiler {

struct OIR {
  struct Operation;

  struct Branch {
    ast::Location *condition;
    std::vector<Operation> then_ops;
    std::vector<Operation> else_ops;
  };

  struct Loop {
    ast::Location *condition;
    std::vector<Operation> body;
  };

  struct Operation {
    std::variant<const ast::Instruction *, const ast::Intrinsic *, Branch, Loop>
        value;
  };

  struct Segment {
    // One task candidate in recording order.
    Vector<Operation> operations;
  };

  Vector<Segment> segments;

  // Indexed by ast::Location::index(). The DSL also owns instruction operands.
  span<const LocationDecl> locations;
};

} // namespace strobe::flowlog::compiler
