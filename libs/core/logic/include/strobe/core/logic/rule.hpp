#pragma once

#include "strobe/core/containers/span.hpp"
#include "strobe/core/logic/atom.hpp"

namespace strobe::logic {

/**
 * \brief Describes a safe stratified Datalog rule.
 * \code{.cpp}
 * struct Rule {
 *   Atom head;
 *   span<const Atom> body;
 *   span<const Atom> negativeBody = {};
 * };
 * \endcode
 *
 * The positive atoms in \c body are evaluated before the negated atoms in
 * \c negativeBody. Every variable in the head or negative body must occur in
 * the positive body. Rules must not introduce recursion through negation.
 */
struct Rule {
  Atom head;
  span<const Atom> body;
  span<const Atom> negativeBody = {};
};

} // namespace strobe::logic
