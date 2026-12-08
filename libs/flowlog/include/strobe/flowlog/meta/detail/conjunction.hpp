#pragma once

#include "strobe/flowlog/meta/detail/concepts.hpp"
#include <tuple>
namespace strobe::flowlog::meta::detail {

template <clause... Clauses> class Conjunction {
public:
  using tag = conjunction_tag;

  template <typename... Ts>
    requires(sizeof...(Ts) == sizeof...(Clauses))
  explicit Conjunction(Ts &&...clauses)
      : m_clauses(std::forward<Ts>(clauses)...) {}

  auto &clauses() & noexcept { return m_clauses; }
  const auto &clauses() const & noexcept { return m_clauses; }
  auto &&clauses() && noexcept { return std::move(m_clauses); }

private:
  std::tuple<Clauses...> m_clauses;
};

template <typename T> decltype(auto) as_tuple(T &&value) noexcept {
  if constexpr (conjunction<std::remove_cvref_t<T>>) {
    return std::forward<T>(value).clauses();
  } else {
    return std::forward_as_tuple(std::forward<T>(value));
  }
}

template <typename Lhs, typename Rhs>
  requires((clause<std::remove_cvref_t<Lhs>> ||
            conjunction<std::remove_cvref_t<Lhs>>) &&
           (clause<std::remove_cvref_t<Rhs>> ||
            conjunction<std::remove_cvref_t<Rhs>>))
[[nodiscard]] auto operator&&(Lhs &&lhs, Rhs &&rhs) noexcept {
  auto combined = std::tuple_cat(as_tuple(std::forward<Lhs>(lhs)),
                                 as_tuple(std::forward<Rhs>(rhs)));

  return std::apply(
      []<typename... Ts>(Ts &&...clauses) {
        return Conjunction<std::remove_cvref_t<Ts>...>{
            std::forward<Ts>(clauses)...};
      },
      std::move(combined));
}

} // namespace strobe::flowlog::meta::detail
