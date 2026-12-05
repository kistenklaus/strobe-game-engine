#pragma once

#include "strobe/core/logic/substitution.hpp"
#include "strobe/flowlog/any.hpp"
#include "strobe/flowlog/detail/concepts.hpp"
#include "strobe/flowlog/detail/model_storage.hpp"

namespace strobe::flowlog {

class Match;

namespace detail {
[[nodiscard]] Match make_match(const logic::Substitution *substitution,
                               detail::ModelStorage *m_model);
}

class Match {
public:
  friend Match detail::make_match(const logic::Substitution *,
                                  detail::ModelStorage *);

  template <detail::entity E> E *operator[](const Any<E> &any) const {
    logic::Variable var = detail::ExtractAny::extract_var<E>(any);
    const detail::EntityStorage *entityStorage =
        m_model->get_entity_storage<E>();
    for (uint32_t i = 0; i < m_substitution->variables.size(); ++i) {
      if (m_substitution->variables[i] == var) {
        logic::Constant value = m_substitution->arguments[i];
        return entityStorage->find<E>(value);
      }
    }
    assert(false && "unmatched variable");
    return nullptr;
  }

private:
  explicit Match(const logic::Substitution *substitution,
                 detail::ModelStorage *model)
      : m_substitution(substitution), m_model(model) {}
  const logic::Substitution *m_substitution;
  detail::ModelStorage *m_model;
};

namespace detail {
inline Match make_match(const logic::Substitution *substitution,
                        detail::ModelStorage *m_model) {
  return Match{substitution, m_model};
}
} // namespace detail

} // namespace strobe::flowlog
