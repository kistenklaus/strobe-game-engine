#pragma once

#include "strobe/core/type_traits/call_operator_traits.hpp"
#include "strobe/core/type_traits/types.hpp"
#include "strobe/flowlog/intr/intr.hpp"
#include "strobe/flowlog/object.hpp"
#include "strobe/jit/dylib.hpp"
#include "strobe/jit/jit.hpp"
#include <concepts>
#include <cstdint>
#include <memory>
#include <tuple>
#include <type_traits>
#include <utility>

namespace strobe::flowlog {

struct Options {
  std::uint32_t pipeline_depth = 2;
};

inline void begin() { intr::begin_ctx(); }

template <typename T> Object<T> external(std::string_view name) {
  intr::MemoryLocation *loc = intr::make_memory(sizeof(T), alignof(T), name);
  intr::mark_external(loc);

  intr::Operation *op = intr::emit_noop();
  op->arguments.push_back(loc);
  intr::serializes_memory(op, loc);

  return Object<T>{loc};
}

namespace detail {

template <typename T, typename Arg>
concept object_castable =
    requires(Arg &&arg) { static_cast<Object<T>>(std::forward<Arg>(arg)); };

template <typename Arg>
concept object_handle = requires(Arg &&arg) {
  typename std::remove_cvref_t<Arg>::runtime_type;
  { arg._location() } -> std::convertible_to<intr::MemoryLocation *>;
};

template <typename Param, typename Arg>
  requires object_castable<std::remove_cvref_t<Param>, Arg> ||
           object_handle<Arg>
auto as_object(Arg &&arg) {
  using T = std::remove_cvref_t<Param>;
  if constexpr (object_castable<T, Arg>) {
    return static_cast<Object<T>>(std::forward<Arg>(arg));
  } else {
    return Object<typename std::remove_cvref_t<Arg>::runtime_type>{
        arg._location()};
  }
}

template <typename Fn, typename... Params, typename... Args>
consteval bool accepts_arguments(Types<Params...>, Types<Args...>) {
  if constexpr (sizeof...(Params) == sizeof...(Args)) {
    return (std::is_lvalue_reference_v<Params> && ...) && requires {
      requires std::is_invocable_v<
          Fn, typename decltype(as_object<Params>(
                  std::declval<Args>()))::runtime_type &...>;
    };
  }
  return false;
}

template <typename Fn, typename... Args>
concept recordable_op =
    std::is_empty_v<Fn> && has_unique_call_operator<Fn> &&
    accepts_arguments<Fn>(call_operator_argument_types_t<Fn>{},
                          Types<Args...>{});

template <typename... Params, typename... T>
void record_accesses(intr::Operation *op, Types<Params...>,
                     const Object<T> &...args) {
  (
      [&] {
        auto *location = args._location();
        op->arguments.push_back(location);
        if constexpr (std::is_const_v<std::remove_reference_t<Params>>) {
          intr::reads_memory(op, location);
        } else {
          intr::modifies_memory(op, location);
        }
      }(),
      ...);
}

template <typename Fn, typename... T>
auto record_op(std::string_view name, bool is_static,
               const Object<T> &...args) {
  using Result = call_operator_return_t<Fn>;
  constexpr bool returns_value = !std::is_void_v<Result>;
  auto *op = intr::emit_op(jit::capture([](void *arg) noexcept {
    auto **argv = static_cast<void **>(arg);
    auto tuple = [&]<size_t... Is>(std::index_sequence<Is...>) {
      constexpr size_t offset = returns_value ? 1 : 0;
      return std::tuple<T &...>{*static_cast<T *>(argv[Is + offset])...};
    }(std::index_sequence_for<T...>{});
    if constexpr (returns_value) {
      std::construct_at(static_cast<Result *>(argv[0]),
                        std::apply(Fn{}, tuple));
    } else {
      std::apply(Fn{}, tuple);
    }
  }));
  op->name = name;

  if constexpr (returns_value) {
    auto *result =
        intr::make_memory(sizeof(Result), alignof(Result),
                          fmt::format("_call_operator_return_t<{}>", op->name));

    if constexpr (!std::is_trivially_destructible_v<Result>) {
      result->destructor = jit::capture([](void *arg) noexcept {
        auto **argv = static_cast<void **>(arg);
        std::destroy_at(static_cast<Result *>(argv[0]));
      });
    }

    op->arguments.push_back(result);
    intr::constructs_memory(op, result);
    record_accesses(op, call_operator_argument_types_t<Fn>{}, args...);
    if (is_static) {
      intr::mark_static(op);
    }
    return Object<Result>{result};
  } else {
    record_accesses(op, call_operator_argument_types_t<Fn>{}, args...);
  }
}

template <typename Fn, typename... Params, typename... Args>
auto record_object_op(std::string_view name, bool is_static, Types<Params...>,
                      Args &&...args) {
  // Converting an argument can record its own operations.
  auto arguments = std::tuple{as_object<Params>(std::forward<Args>(args))...};
  return std::apply(
      [&](const auto &...objects) {
        return record_op<Fn>(name, is_static, objects...);
      },
      arguments);
}

} // namespace detail

template <typename Fn, typename... Args>
  requires detail::recordable_op<Fn, Args...>
inline auto named_op(std::string_view name, Fn, Args &&...args) {
  return detail::record_object_op<Fn>(name, false,
                                      call_operator_argument_types_t<Fn>{},
                                      std::forward<Args>(args)...);
}

template <typename Fn, typename... Args>
  requires detail::recordable_op<Fn, Args...> &&
           (!std::is_void_v<call_operator_return_t<Fn>>)
inline auto named_static_op(std::string_view name, Fn, Args &&...args) {
  return detail::record_object_op<Fn>(name, true,
                                      call_operator_argument_types_t<Fn>{},
                                      std::forward<Args>(args)...);
}

template <typename Fn, typename... Args>
  requires detail::recordable_op<Fn, Args...> &&
           (!std::is_void_v<call_operator_return_t<Fn>>)
inline auto static_op(Fn, Args &&...args) {
  return named_static_op(__PRETTY_FUNCTION__, Fn{},
                         std::forward<Args>(args)...);
}

template <typename Fn, typename... Args>
  requires detail::recordable_op<Fn, Args...>
inline auto op(Fn, Args &&...args) {
  return named_op(__PRETTY_FUNCTION__, Fn{}, std::forward<Args>(args)...);
}

template <typename T>
  requires std::is_copy_constructible_v<T>
Object<T> clone(const Object<T> &obj) noexcept {
  return flowlog::op([](const T &v) -> T { return v; }, obj);
}

template <typename T, typename U>
  requires std::is_object_v<T> && requires(const U &v) { static_cast<T>(v); }
Object<T> into(const Object<U> &obj) noexcept {
  return flowlog::op([](const U &v) noexcept -> T { return static_cast<T>(v); },
                     obj);
}

template <typename T> void discard(Object<T> obj) noexcept {
  intr::discard(obj._location());
}

inline void fork() noexcept { intr::task_fork(); }

inline jit::Dylib end(Options options = {}) {
  return intr::end_ctx(options.pipeline_depth);
}

} // namespace strobe::flowlog
