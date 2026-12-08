#pragma once

#include "strobe/flowlog/meta/detail/allocator.hpp"
#include "strobe/flowlog/meta/detail/clause.hpp"
#include "strobe/flowlog/meta/detail/concepts.hpp"
#include <cassert>

namespace strobe::flowlog::meta::detail {

template <ground_clause Head>
void operator|=(Head &&head, [[maybe_unused]] bool value) {
  assert(value && "We cannot assert clause |= false!");
  using Extract = ExtractClause;
  engine_t *engine = Extract::extract_engine(head);
  const auto &arguments = Extract::extract_arguments(head);
  auto constants = std::apply(
      [](const auto &...terms) {
        return std::array<logic::Constant, sizeof...(terms)>{
            terms.constant()...};
      },
      arguments);
  engine->insert(logic::Fact{Extract::extract_predicate(head), constants});
}

} // namespace strobe::flowlog::meta::detail
