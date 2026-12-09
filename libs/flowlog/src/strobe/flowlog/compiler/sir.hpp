#pragma once

#include "strobe/core/containers/small_vector.hpp"
#include "strobe/core/containers/vector.hpp"
#include "strobe/flowlog/compiler/lir.hpp"
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <variant>

namespace strobe::flowlog::compiler {

// Physical submit schedule. Location declarations and literals borrow the DSL.
struct SIR {
  using resource_id = std::uint32_t;
  using invocation_id = std::uint32_t;
  using job_id = std::uint32_t;
  using slot_id = std::uint32_t;
  using entry_id = std::uint32_t;

  struct Resource {
    resource_id index;
    LIR::Location location;
  };

  using Argument = std::variant<resource_id, const ast::Literal *>;

  struct Call {
    std::optional<jit::FnCapture> fn;
    Vector<Argument> arguments{};
    std::optional<resource_id> result; // Constructor destination.
    bool lazy = false; // Construct once per resource, when the call executes.
  };

  struct Branch {
    resource_id condition;
    jit::FnCapture to_bool;
    Vector<invocation_id> then_ops;
    Vector<invocation_id> else_ops;
  };

  struct Loop {
    resource_id condition;
    jit::FnCapture to_bool;
    Vector<invocation_id> body;
  };

  struct LifetimeEnd {
    resource_id resource;
    bool if_constructed;
  };

  struct Invocation {
    std::variant<Call, Branch, Loop, LifetimeEnd> value;
  };

  struct Job {
    job_id index = std::numeric_limits<job_id>::max();
    Vector<invocation_id> invocations{};
    Vector<resource_id> accesses{};
  };

  enum class DependencySource {
    CurrentSubmit,
    Stored, // The handle before this entry began submitting.
  };

  struct Submit {
    std::optional<job_id> job; // Empty for external touch slots.
    SmallVector<slot_id, 1> publish_slots{};
    SmallVector<std::pair<slot_id, DependencySource>> dependencies;
  };

  struct External {
    std::string name;
    resource_id resource;
    slot_id handle_slot;
  };

  struct Entry {
    entry_id index;
    Vector<slot_id> nodes{}; // Indices into submits, in submission order.
  };

  Vector<Resource> resources;
  Vector<Invocation> invocations;
  Vector<Job> jobs;
  Job init;
  Job shutdown;
  Vector<Entry> entries;
  entry_id cycle_start = 0; // Entry selected after the last entry.
  Vector<External> externals;
  Vector<Submit> submits;
};

} // namespace strobe::flowlog::compiler
