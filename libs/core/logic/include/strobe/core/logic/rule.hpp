#pragma once

#include "strobe/core/containers/span.hpp"
#include "strobe/core/logic/atom.hpp"

namespace strobe::logic {

struct Rule {
  Atom head;
  span<const Atom> body;
};


}
