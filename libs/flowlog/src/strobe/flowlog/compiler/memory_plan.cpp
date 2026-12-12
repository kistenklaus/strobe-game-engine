#include "strobe/flowlog/compiler/memory_plan.hpp"
#include "strobe/core/memory/align.hpp"
#include "strobe/flowlog/abi.hpp"
#include <algorithm>
#include <cstdint>

namespace strobe::flowlog::compiler {

MemoryPlan plan_memory(const SIR &sir) {
  ZoneScopedN("flowlog::plan_memory");
  MemoryPlan plan;
  plan.resource_offsets.resize(sir.resources.size());
  plan.guard_offsets.resize(sir.resources.size());
  plan.alignment = std::max(alignof(JobHandle), alignof(std::uint32_t));

  std::size_t offset = 0;
  for (const auto &resource : sir.resources) {
    const auto &type = *resource.location.declaration.type;
    const auto alignment = static_cast<std::size_t>(type.align);
    offset = memory::align_up(offset, alignment);
    plan.resource_offsets[resource.index] = offset;
    offset += type.size;
    plan.alignment = std::max(plan.alignment, alignment);
  }

  plan.jid_offset = memory::align_up(offset, alignof(JobHandle));
  const auto jid_end = plan.jid_offset + sir.submits.size() * sizeof(JobHandle);
  plan.entry_offset = memory::align_up(jid_end, alignof(std::uint32_t));
  plan.size = plan.entry_offset + sizeof(std::uint32_t);

  for (const auto &invocation : sir.invocations) {
    std::optional<SIR::resource_id> guarded;
    if (const auto *call = std::get_if<SIR::Call>(&invocation.value);
        call && call->lazy) {
      guarded = call->result;
    } else if (const auto *definition =
                   std::get_if<SIR::ConstantDefinition>(&invocation.value);
               definition && definition->lazy) {
      guarded = definition->result;
    } else if (const auto *end =
                   std::get_if<SIR::LifetimeEnd>(&invocation.value);
               end && end->if_constructed) {
      guarded = end->resource;
    }
    if (guarded && !plan.guard_offsets[*guarded]) {
      plan.guard_offsets[*guarded] = plan.size++;
    }
  }
  return plan;
}

} // namespace strobe::flowlog::compiler
