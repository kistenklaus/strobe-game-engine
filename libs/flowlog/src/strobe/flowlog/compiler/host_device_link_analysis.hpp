#pragma once

#include "strobe/flowlog/compiler/cdir.hpp"
#include "strobe/flowlog/compiler/tir.hpp"

namespace strobe::flowlog::compiler {

[[nodiscard]] CDIR analyze_host_device_links(const TIR &tir, const DDIR &ddir);

} // namespace strobe::flowlog::compiler
