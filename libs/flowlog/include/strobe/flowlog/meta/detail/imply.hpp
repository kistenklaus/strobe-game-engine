#pragma once

#include "strobe/flowlog/meta/detail/clause.hpp"
#include "strobe/flowlog/meta/detail/concepts.hpp"
#include "strobe/flowlog/meta/detail/conjunction.hpp"

namespace strobe::flowlog::meta::detail {

template <clause Head, conjunction Body>
void operator|=(Head &&head, Body &&body) {
  using Extract = ExtractClause;
  engine_t *engine = Extract::extract_engine(head);

  std::apply(
      [&](const auto &...clauses) {
        auto make_atoms = [&]<bool Negated>() {
          auto selected = std::tuple_cat(([&](const auto &c) {
            if constexpr (std::remove_cvref_t<decltype(c)>::is_negated ==
                          Negated)
              return std::tie(c);
            else
              return std::tuple<>{};
          }(clauses))...);

          return std::apply(
              [&](const auto &...cs) {
                return std::array<logic::Atom, sizeof...(cs)>{
                    Extract::extract_atom(cs)...};
              },
              selected);
        };

        auto positive = make_atoms.template operator()<false>();
        auto negative = make_atoms.template operator()<true>();

        engine->rule(
            logic::Rule{Extract::extract_atom(head), positive, negative});
      },
      body.clauses());
}

template <clause Head, clause Body>
inline void operator|=(Head &&head, Body &&body) {
  head |= Conjunction<Body>{std::forward<Body>(body)};
}

} // namespace strobe::flowlog::meta::detail
