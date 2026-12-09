#pragma once

#include "strobe/flowlog/compiler/dir.hpp"

namespace strobe::flowlog::compiler {

[[nodiscard]] DIR analyze_dependencies(OIR oir);

} // namespace strobe::flowlog::compiler
