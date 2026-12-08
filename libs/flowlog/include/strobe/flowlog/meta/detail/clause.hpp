#pragma once

#include "strobe/core/logic/engine.hpp"
#include "strobe/core/logic/predicate.hpp"
#include "strobe/core/logic/substitution.hpp"
#include "strobe/core/logic/term.hpp"
#include "strobe/flowlog/meta/detail/allocator.hpp"
#include "strobe/flowlog/meta/detail/concepts.hpp"
#include "strobe/flowlog/meta/detail/model_storage.hpp"
#include "strobe/flowlog/meta/match.hpp"
#include <array>
#include <cstdint>

namespace strobe::flowlog::meta {
template <detail::entity... Args> class Relation;
}

namespace strobe::flowlog::meta::detail {

class ExtractClause;

template <bool Negate, bool Ground, detail::entity... Args> class Clause {
public:
  friend class ExtractClause;
  using tag = clause_tag;
  static constexpr bool is_negated = Negate;
  static constexpr bool is_ground = Ground && !is_negated;
  static constexpr size_t arity = sizeof...(Args);

  friend class strobe::flowlog::meta::Relation<Args...>;
  friend class Clause<!Negate, Ground, Args...>;
  [[nodiscard]] Clause<!Negate, Ground, Args...> operator!() const noexcept {
    return Clause<!Negate, Ground, Args...>{m_predicate, m_args, m_model};
  }

  [[nodiscard]] bool operator*() const noexcept
    requires(is_ground)
  {
    auto constants = std::apply(
        [](const auto &...terms) {
          return std::array<logic::Constant, sizeof...(terms)>{
              terms.constant()...};
        },
        m_args);
    return m_model->engine.contains(logic::Fact{
        .predicate = m_predicate,
        .arguments = constants,
    });
  }

  [[nodiscard]] std::generator<Match> operator*() const noexcept
    requires(!is_ground && !is_negated)
  {
    for (const logic::Substitution &substitution :
         m_model->engine.query(logic::Atom{
             .predicate = m_predicate,
             .arguments = m_args,
         })) {
      co_yield detail::make_match(&substitution, m_model);
    };
    co_return;
  }

private:
  explicit Clause(logic::Predicate predicate,
                  std::array<logic::Term, arity> args,
                  detail::ModelStorage *model) noexcept
      : m_predicate(predicate), m_args(args), m_model(model) {}

  logic::Predicate m_predicate;
  std::array<logic::Term, arity> m_args;
  detail::ModelStorage *m_model;
};

class ExtractClause {
public:
  template <clause C>
  static engine_t *extract_engine(const C &clause) noexcept {
    return &clause.m_model->engine;
  }

  template <clause C>
  static logic::Predicate extract_predicate(const C &clause) noexcept {
    return clause.m_predicate;
  }

  template <clause C>
  static const auto &extract_arguments(const C &clause) noexcept {
    return clause.m_args;
  }

  template <clause C>
  static logic::Atom extract_atom(const C &clause) noexcept {
    return {extract_predicate(clause), extract_arguments(clause)};
  }
};

} // namespace strobe::flowlog::meta::detail
