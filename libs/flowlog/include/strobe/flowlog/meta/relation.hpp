#pragma once

#include "strobe/core/logic/predicate.hpp"
#include "strobe/flowlog/meta/any.hpp"
#include "strobe/flowlog/meta/detail/allocator.hpp"
#include "strobe/flowlog/meta/detail/clause.hpp"
#include "strobe/flowlog/meta/detail/concepts.hpp"
#include "strobe/flowlog/meta/entity.hpp"
#include <concepts>

namespace strobe::flowlog::meta {

class Model;

template <detail::entity... Args>
class Relation : detail::ExtractEntity, detail::ExtractAny {
public:
  friend class Model;
  static constexpr size_t arity = sizeof...(Args);

  template <detail::term... Terms> [[nodiscard]] auto operator()(Terms &&...args) {
    static_assert(sizeof...(Terms) == arity);

    std::array<logic::Term, arity> arguments{([&](auto &&term) -> logic::Term {
      if constexpr (detail::any<decltype(term)>) {
        return logic::Term{extract_var(term)};
      } else {
        static_assert(detail::constant<decltype(term)>);
        return logic::Term{extract_const(term)};
      }
    }(std::forward<Terms>(args)))...};

    constexpr bool Ground = (detail::constant<Terms> && ...);

    return detail::Clause<false, Ground, Args...>{m_predicate, arguments,
                                                  m_model};
  }

public:
  explicit Relation(logic::Predicate predicate,
                    detail::ModelStorage *model) noexcept
      : m_predicate(predicate), m_model(model) {}

  logic::Predicate m_predicate;
  detail::ModelStorage *m_model;
};

} // namespace strobe::flowlog::meta
