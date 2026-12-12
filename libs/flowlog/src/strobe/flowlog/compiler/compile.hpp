#pragma once

#include "strobe/flowlog/compiler/dsl.hpp"
#include "strobe/flowlog/flowlog.hpp"
#include "strobe/jit/dylib.hpp"
#include <cstdint>

namespace strobe::flowlog::compiler {

jit::Dylib compile(DSL dsl, const Options& options);

} // namespace strobe::flowlog::compiler
