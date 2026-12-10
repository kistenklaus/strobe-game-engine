#pragma once

#include "strobe/flowlog/compiler/sir.hpp"
#include <cstddef>
#include <optional>

namespace strobe::flowlog::compiler {

struct MemoryPlan {
  Vector<std::size_t> resource_offsets;
  Vector<std::optional<std::size_t>>
      guard_offsets; // One byte per guarded resource.
  std::size_t jid_offset;
  std::size_t entry_offset;
  std::size_t size;
  std::size_t alignment;
};

[[nodiscard]] MemoryPlan plan_memory(const SIR &sir);

} // namespace strobe::flowlog::compiler
