#pragma once

#include "strobe/flowlog/compiler/dsl.hpp"
#include "strobe/jit/dylib.hpp"
#include <cstdint>

namespace strobe::flowlog::compiler {

jit::Dylib compile(DSL dsl, std::uint32_t pipeline_depth);

} // namespace strobe::flowlog::compiler
