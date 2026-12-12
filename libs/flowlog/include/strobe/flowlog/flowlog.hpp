#pragma once

#include "strobe/flowlog/object.hpp"
#include <array>
#include <concepts>
#include <cstdint>
#include <new>
#include <tracy/Tracy.hpp>
#include <tuple>
#include <type_traits>
#include <utility>

namespace strobe::flowlog {

struct Options {
  std::uint32_t host_pipeline_depth = 2;
  std::uint32_t device_pipeline_depth = 2;
};

inline void begin() { frontend::begin_frame(); }

template <typename T> Object<T> external(std::string_view name) {
  return Object<T>::_from_location(frontend::decl_location(
      frontend::decl_type<T>(), Storage::External, name));
}

namespace detail {

using frontend::detail::call_operator_ref_t;

template <typename T, typename Arg>
concept object_castable =
    requires(Arg &&arg) { static_cast<Object<T>>(std::forward<Arg>(arg)); };

template <typename Arg>
concept object_handle = requires(Arg &&arg) {
  typename std::remove_cvref_t<Arg>::runtime_type;
  { arg._location() } -> std::same_as<frontend::location>;
};

template <typename Param, typename Arg>
  requires object_castable<std::remove_cvref_t<Param>, Arg> ||
           object_handle<Arg>
auto as_object(Arg &&arg) {
  using T = std::remove_cvref_t<Param>;
  if constexpr (object_castable<T, Arg>) {
    return static_cast<Object<T>>(std::forward<Arg>(arg));
  } else {
    using ObjectType = Object<typename std::remove_cvref_t<Arg>::runtime_type>;
    return ObjectType::_from_location(arg._location());
  }
}

template <typename Fn, typename... Params, typename... Args>
consteval bool accepts_arguments(Types<Params...>, Types<Args...>) {
  if constexpr (sizeof...(Params) == sizeof...(Args)) {
    return (std::is_lvalue_reference_v<Params> && ...) && requires {
      requires std::is_invocable_v<
          call_operator_ref_t<Fn>,
          typename decltype(as_object<Params>(
              std::declval<Args>()))::runtime_type &...>;
    };
  }
  return false;
}

template <typename Fn, typename... Args>
concept recordable_op =
    std::is_trivially_copyable_v<Fn> && std::is_trivially_destructible_v<Fn> &&
    has_unique_call_operator<Fn> &&
    accepts_arguments<Fn>(call_operator_argument_types_t<Fn>{},
                          Types<Args...>{});

template <typename Param, typename T>
using RecordedRef =
    std::conditional_t<std::is_const_v<std::remove_reference_t<Param>>,
                       const T &, T &>;

template <typename Fn, typename Result, typename... Args> struct Construct {
  [[no_unique_address]] Fn fn;

  void operator()(std::remove_cv_t<Result> *destination,
                  Args... args) noexcept {
    ::new (static_cast<void *>(destination))
        Result(static_cast<call_operator_ref_t<Fn>>(fn)(args...));
  }
};

template <typename Fn, typename... Args> struct Invoke {
  [[no_unique_address]] Fn fn;

  void operator()(Args... args) noexcept {
    static_cast<call_operator_ref_t<Fn>>(fn)(args...);
  }
};

template <typename Fn, typename... Params, typename... T>
auto record_op(std::string_view name, Storage storage, Fn &fn, Types<Params...>,
               const Object<T> &...args) {
  using Result = call_operator_return_t<Fn>;
  if constexpr (std::is_void_v<Result>) {
    const std::array<frontend::location, sizeof...(T)> locations{
        args._location()...};
    frontend::emit(
        Invoke<Fn, RecordedRef<Params, T>...>{std::move_if_noexcept(fn)},
        locations, name);
  } else {
    const auto result =
        frontend::decl_location(frontend::decl_type<Result>(), storage, name);
    const std::array locations{result, args._location()...};
    frontend::emit(
        Construct<Fn, Result, RecordedRef<Params, T>...>{
            std::move_if_noexcept(fn)},
        locations, name);
    return Object<Result>::_from_location(result);
  }
}

template <typename Fn, typename... Params, typename... Args>
auto record_object_op(std::string_view name, Storage storage, Fn &fn,
                      Types<Params...> parameters, Args &&...args) {
  // Converting an argument can record its own operations.
  auto arguments = std::tuple{as_object<Params>(std::forward<Args>(args))...};
  return std::apply(
      [&](const auto &...objects) {
        return record_op(name, storage, fn, parameters, objects...);
      },
      arguments);
}

template <typename Arg>
concept condition =
    object_handle<Arg> &&
    requires(const typename std::remove_cvref_t<Arg>::runtime_type &value) {
      static_cast<bool>(value);
    };

} // namespace detail

template <typename Fn, typename... Args>
  requires detail::recordable_op<Fn, Args...>
inline auto named_op(std::string_view name, Fn fn, Args &&...args) {
  return detail::record_object_op(name, Storage::Auto, fn,
                                  call_operator_argument_types_t<Fn>{},
                                  std::forward<Args>(args)...);
}

template <typename Fn, typename... Args>
  requires detail::recordable_op<Fn, Args...> &&
           (!std::is_void_v<call_operator_return_t<Fn>>)
inline auto named_static_op(std::string_view name, Fn fn, Args &&...args) {
  return detail::record_object_op(name, Storage::Static, fn,
                                  call_operator_argument_types_t<Fn>{},
                                  std::forward<Args>(args)...);
}

template <typename Fn, typename... Args>
  requires detail::recordable_op<Fn, Args...> &&
           (!std::is_void_v<call_operator_return_t<Fn>>)
inline auto static_op(Fn fn, Args &&...args) {
  return named_static_op(__PRETTY_FUNCTION__, std::move_if_noexcept(fn),
                         std::forward<Args>(args)...);
}

template <typename Fn, typename... Args>
  requires detail::recordable_op<Fn, Args...>
inline auto op(Fn fn, Args &&...args) {
  return named_op(__PRETTY_FUNCTION__, std::move_if_noexcept(fn),
                  std::forward<Args>(args)...);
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
  frontend::discard(obj._location());
}

inline void fork() noexcept { frontend::fork(); }

inline void begin_block() noexcept { frontend::begin(); }

// Closes the innermost explicit block, branch, or loop.
inline void end_block() { frontend::end(); }

template <detail::condition Arg> void when(const Arg &condition) {
  frontend::when(condition._location());
}

inline void otherwise() { frontend::otherwise(); }

template <detail::condition Arg> void loop(const Arg &condition) {
  frontend::loop(condition._location());
}

inline jit::Dylib end(Options options = {}) {
  ZoneScopedN("flowlog::end");
  return frontend::end_frame(options);
}

} // namespace strobe::flowlog
