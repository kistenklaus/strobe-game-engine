#pragma once

#include "strobe/core/containers/vector.hpp"
#include "strobe/flowlog/repr/entry_model.hpp"
#include <optional>

namespace strobe::flowlog::repr::compiler {

struct MemoryPlan {
  Vector<size_t> resource_offsets; // Indexed by resource ID.
  // Offsets of one-byte flags, indexed by resource ID.
  Vector<std::optional<size_t>> construction_guard_offsets;
  size_t jid_offset;
  size_t entry_offset; // Offset of the current uint32_t entry index.
  size_t size;
  size_t align;
};

MemoryPlan plan_memory(const EntryModel &model);

} // namespace strobe::flowlog::repr::compiler
