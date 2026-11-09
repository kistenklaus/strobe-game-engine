#pragma once

#include "strobe/core/containers/inplace_vector.hpp"
#include "strobe/core/containers/span.hpp"
#include "strobe/core/logic/config.hpp"
#include "strobe/core/logic/constant.hpp"
#include "strobe/core/logic/predicate.hpp"

namespace strobe::logic {

struct Fact {
  Predicate predicate;
  span<const Constant> arguments;
};

} // namespace strobe::logic
