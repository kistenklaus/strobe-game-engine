#pragma once

#include "strobe/flowlog/intr/entry_model.hpp"
#include "strobe/flowlog/intr/memory_plan.hpp"
#include "strobe/jit/module.hpp"

namespace strobe::flowlog::compiler {

jit::Module codegen(const EntryModel &model, const MemoryPlan &memory_plan);

} // namespace strobe::flowlog::compiler
