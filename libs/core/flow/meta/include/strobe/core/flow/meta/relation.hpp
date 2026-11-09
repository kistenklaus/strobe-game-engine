#pragma once

#include "strobe/core/flow/meta/clause.hpp"
#include "strobe/core/flow/meta/entity.hpp"
#include "strobe/core/flow/meta/instance.hpp"
#include <concepts>
namespace strobe::flow::meta {

class Relation {
public:
  template <std::convertible_to<flow::meta::Instance>... Entities>
  meta::Clause operator()(Entities &&...args);
};

} // namespace strobe::flow::meta
