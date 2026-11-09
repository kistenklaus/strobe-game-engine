#pragma once

#include "strobe/core/containers/span.hpp"
#include "strobe/core/logic/constant.hpp"

namespace strobe::logic {

struct Substitution {
  span<const Constant> arguments;
};

} // namespace strobe::logic
