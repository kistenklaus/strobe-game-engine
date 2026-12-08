#pragma once

#include "strobe/flowlog/meta/entity.hpp"
#include <concepts>
#include <type_traits>

namespace strobe::flowlog::meta::detail {

template <typename T>
concept entity = std::is_base_of_v<Entity, T>;

struct any_tag {};

template <typename T>
concept any = requires {
  requires std::same_as<typename std::remove_cvref_t<T>::tag, any_tag>;
};

template <typename T>
concept constant =
    std::is_pointer_v<std::remove_cvref_t<T>> &&
    std::is_base_of_v<Entity, std::remove_pointer_t<std::remove_cvref_t<T>>>;

template <typename T>
concept term = any<T> || constant<T>;

struct clause_tag {};

template <typename T>
concept clause = requires {
  requires std::same_as<typename std::remove_cvref_t<T>::tag, clause_tag>;
};

template <typename T>
concept ground_clause = clause<T> && T::is_ground == true;

struct conjunction_tag {};

template <typename T>
concept conjunction = requires {
  requires std::same_as<typename std::remove_cvref_t<T>::tag, conjunction_tag>;
};

} // namespace strobe::flowlog::meta::detail
