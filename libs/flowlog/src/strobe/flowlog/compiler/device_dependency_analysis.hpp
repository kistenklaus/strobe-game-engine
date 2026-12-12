#pragma once

#include "strobe/flowlog/compiler/ddir.hpp"
#include "strobe/flowlog/compiler/oir.hpp"

namespace strobe::flowlog::compiler {

[[nodiscard]] DDIR analyze_device_dependencies(const OIR &oir);

} // namespace strobe::flowlog::compiler
