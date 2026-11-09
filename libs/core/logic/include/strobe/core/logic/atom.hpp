#pragma once

#include "strobe/core/containers/inplace_vector.hpp"
#include "strobe/core/containers/span.hpp"
#include "strobe/core/logic/config.hpp"
#include "strobe/core/logic/predicate.hpp"
#include "strobe/core/logic/term.hpp"

namespace strobe::logic {

struct Atom {
  Predicate predicate;
  span<const Term> arguments;
};

} // namespace strobe::logic
