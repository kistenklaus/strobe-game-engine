#pragma once

#include "strobe/core/containers/span.hpp"
#include "strobe/core/logic/constant.hpp"
#include "strobe/core/logic/variable.hpp"

namespace strobe::logic {

/**
 * \brief Associates the distinct variables of a query with constant values.
 * \code{.cpp}
 * struct Substitution {
 *   span<const Variable> variables;
 *   span<const Constant> arguments;
 * };
 * \endcode
 *
 * Variables are ordered by their first occurrence in the queried atom. Each
 * entry in \c arguments is the value of the variable at the same index in
 * \c variables.
 *
 * \attention 1. Views returned by Engine::query remain valid only until the
 * generator advances or is destroyed.
 */
struct Substitution {
  span<const Variable> variables;
  span<const Constant> arguments;
};

} // namespace strobe::logic
