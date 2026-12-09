#pragma once

#include "strobe/core/containers/vector.hpp"
#include "strobe/core/graph/graph.hpp"
#include "strobe/flowlog/compiler/dir.hpp"
#include "strobe/flowlog/frontend/storage.hpp"
#include <optional>
#include <variant>
#include <vector>

namespace strobe::flowlog::compiler {

struct LIR {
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

  struct LifetimeEnd {
    ast::Location *location;
    // The location may be unconstructed on this execution path.
    bool if_constructed = false;
  };

  struct Operation {
    std::variant<const ast::Instruction *, Branch, Loop, LifetimeEnd> value;
    // A submit instruction that constructs its target on first execution.
    bool lazy = false;
  };

  struct Segment {
    Vector<Operation> operations;
  };

  enum class DependencyKind {
    SameSubmit,
    InterSubmit,
  };

  struct Dependency {
    std::optional<DIR::Dependency> carried;

    DependencyKind kind() const noexcept {
      return carried ? DependencyKind::InterSubmit : DependencyKind::SameSubmit;
    }
  };

  struct Location {
    LocationDecl declaration;
    // Effective storage after phase placement and lifetime analysis.
    frontend::Storage storage;
    bool discarded_at_boundary = false;
  };

  Vector<Operation> init;
  // The same-submit edges form a DAG. Inter-submit edges may close cycles.
  Graph<Segment, Dependency> submit;
  Vector<Operation> shutdown;

  // Indexed by ast::Location::index(). Pointers borrow the DSL.
  Vector<Location> locations;
};

} // namespace strobe::flowlog::compiler
