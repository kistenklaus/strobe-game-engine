#pragma once

#include "strobe/flowlog/repr/entry_model.hpp"
#include "strobe/flowlog/repr/memory_plan.hpp"
#include "strobe/jit/module.hpp"

namespace strobe::flowlog::repr::compiler {

jit::Module codegen(const EntryModel &model, const MemoryPlan &memory_plan);

} // namespace strobe::flowlog::repr::compiler
