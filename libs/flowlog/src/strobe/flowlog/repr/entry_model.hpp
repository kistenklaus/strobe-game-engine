#pragma once

#include "strobe/core/containers/small_vector.hpp"
#include "strobe/core/containers/vector.hpp"
#include "strobe/flowlog/repr/intr/memory_location.hpp"
#include "strobe/flowlog/repr/intr/operation.hpp"
#include "strobe/flowlog/repr/task_model.hpp"
#include <limits>
#include <optional>
#include <utility>
#include <variant>

namespace strobe::flowlog::repr::compiler {

using resource_id = uint32_t;
using invocation_id = uint32_t;
using job_id = uint32_t;
using slot_id = uint32_t;
using entry_id = int32_t;

struct Resource {
  resource_id index;
  const intr::MemoryLocation *location;
};

using InvocationArg = std::variant<resource_id, Vector<std::byte>>;

struct Invocation {
  invocation_id index;
  const intr::Operation *operation;
  Vector<InvocationArg> arguments;
  std::optional<resource_id> lazy_result;
  std::optional<slot_id> construction_guard; // Run only when this slot holds a handle.
};

struct Job {
  job_id index;
  Vector<invocation_id> invocations;
  Vector<resource_id> accesses;
};

enum class DependencySource {
  CurrentSubmit,
  Stored, // An earlier job handle or an external's touch handle.
};

struct Submit {
  std::optional<job_id> job; // Empty for external handle slots.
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
  Vector<slot_id> nodes; // Indices into submits, in submission order.
};

struct EntryModel {

  Vector<Resource> resources;
  Vector<Invocation> invocations;
  Vector<Job> jobs;
  Job init;
  Job shutdown;
  Vector<Entry> entries;
  entry_id cycle_start; // Entry to submit after the last entry.
  Vector<External> externals;

  Vector<Submit> submits; // Indexed by handle slot.
};

EntryModel build_entry_model(TaskModel &model, uint32_t pipeline_depth);

} // namespace strobe::flowlog::repr::compiler
