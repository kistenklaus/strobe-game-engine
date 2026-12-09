#pragma once

#include "strobe/flowlog/compiler/memory_plan.hpp"
#include "strobe/jit/module.hpp"

namespace strobe::flowlog::compiler {

[[nodiscard]] jit::Module codegen(const SIR &sir, const MemoryPlan &memory);

} // namespace strobe::flowlog::compiler
