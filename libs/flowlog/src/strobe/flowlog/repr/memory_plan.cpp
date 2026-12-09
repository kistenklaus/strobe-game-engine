#include "strobe/flowlog/repr/memory_plan.hpp"
#include "strobe/core/memory/align.hpp"
#include "strobe/flowlog/abi.hpp"
#include <algorithm>
#include <cstdint>

namespace strobe::flowlog::repr::compiler {

MemoryPlan plan_memory(const EntryModel &model) {
  MemoryPlan plan;
  plan.resource_offsets.resize(model.resources.size());
  plan.construction_guard_offsets.resize(model.resources.size());
  plan.align = std::max(alignof(JobHandle), alignof(std::uint32_t));

  size_t offset = 0;
  for (const Resource &resource : model.resources) {
    const auto &location = *resource.location;
    offset = memory::align_up(offset, location.align);
    plan.resource_offsets[resource.index] = offset;
    offset += location.size;
    plan.align = std::max(plan.align, location.align);
  }

  plan.jid_offset = memory::align_up(offset, alignof(JobHandle));
  const size_t jid_end =
      plan.jid_offset + model.submits.size() * sizeof(JobHandle);
  plan.entry_offset = memory::align_up(jid_end, alignof(std::uint32_t));
  plan.size = plan.entry_offset + sizeof(std::uint32_t);
  for (const Invocation &invocation : model.invocations) {
    if (const auto resource = invocation.lazy_result) {
      plan.construction_guard_offsets[*resource] = plan.size++;
    }
  }
  return plan;
}

} // namespace strobe::flowlog::repr::compiler
