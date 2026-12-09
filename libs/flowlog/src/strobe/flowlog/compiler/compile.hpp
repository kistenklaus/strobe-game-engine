#pragma once

#include "strobe/flowlog/compiler/dsl.hpp"
#include "strobe/jit/dylib.hpp"

namespace strobe::flowlog::compiler {

jit::Dylib compile(DSL dsl);

} // namespace strobe::flowlog::compiler
