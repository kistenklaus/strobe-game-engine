#pragma once

#include "strobe/core/type_traits/call_operator_traits.hpp"
#include "strobe/core/type_traits/types.hpp"
#include "strobe/flowlog/intr/intr.hpp"
#include "strobe/flowlog/object.hpp"
#include "strobe/jit/dylib.hpp"
#include "strobe/jit/jit.hpp"
#include <memory>
#include <tuple>
#include <type_traits>
#include <utility>

namespace strobe::flowlog {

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

template <typename Fn, typename... Args>
concept object_factory =
    std::is_invocable_v<
        Fn, typename std::remove_cvref_t<Args>::runtime_type &...> &&
    std::is_empty_v<Fn> && !std::same_as<call_operator_return_t<Fn>, void>;

template <typename Fn, typename... Args>
  requires object_factory<Fn, Args...>
inline auto record_object_op(std::string_view name, bool is_static,
                             Args &&...args)
    -> Object<call_operator_return_t<Fn>> {

  intr::Operation *op = intr::emit_op(jit::capture([](void *arg) noexcept {
    void **argv = static_cast<void **>(arg);
    auto tuple = [&]<size_t... Is>(std::index_sequence<Is...>) {
      return std::tuple<typename std::remove_cvref_t<Args>::runtime_type &...>{
          *static_cast<typename std::remove_cvref_t<Args>::runtime_type *>(
              argv[Is + 1])...};
    }(std::index_sequence_for<Args...>{});
    std::construct_at<call_operator_return_t<Fn>>(
        static_cast<call_operator_return_t<Fn> *>(argv[0]),
        std::apply(Fn{}, tuple));
  }));
  op->name = name;

  using return_type = call_operator_return_t<Fn>;
  intr::MemoryLocation *return_loc =
      intr::make_memory(sizeof(return_type), alignof(return_type),
                        fmt::format("_call_operator_return_t<{}>", op->name));

  if constexpr (!std::is_trivially_destructible_v<return_type>) {
    return_loc->destructor = jit::capture([](void *arg) noexcept {
      void **argv = static_cast<void **>(arg);
      auto *ptr = static_cast<return_type *>(argv[0]);
      std::destroy_at(ptr);
    });
  }

  op->arguments.push_back(return_loc);
  intr::constructs_memory(op, return_loc);

  [&]<typename... FnArgs>(Types<FnArgs...>) {
    (
        [&]<typename FnArg, typename Arg>(Arg &&arg) {
          static_assert(
              std::is_lvalue_reference_v<FnArgs>,
              "flowlog::op requires all arguments to be lvalue references!");
          op->arguments.push_back(args._location());
          if constexpr (std::is_const_v<std::remove_reference_t<FnArg>>) {
            intr::reads_memory(op, arg._location());
          } else {
            intr::modifies_memory(op, arg._location());
          }
        }.template operator()<FnArgs, Args>(std::forward<Args>(args)),
        ...);
  }(call_operator_argument_types_t<Fn>{});
  if (is_static) {
    intr::mark_static(op);
  }
  return Object<return_type>{return_loc};
}

} // namespace detail

template <typename Fn, typename... Args>
  requires detail::object_factory<Fn, Args...>
inline auto named_op(std::string_view name, Fn, Args &&...args)
    -> Object<call_operator_return_t<Fn>> {
  return detail::record_object_op<Fn>(name, false, std::forward<Args>(args)...);
}

/**
 * \brief Records a named factory for an object with static storage duration.
 * \code{.cpp}
 * template <typename Fn, typename... Args>
 *   requires detail::object_factory<Fn, Args...>
 * auto named_static_op(std::string_view name, Fn factory, Args &&...args)
 *     -> Object<call_operator_return_t<Fn>>;
 * \endcode
 *
 * \param name Name of the recorded operation.
 * \param factory Stateless callable that constructs the object.
 * \param args Symbolic inputs to the factory.
 * \return The symbolic object, constructed once per materialized slot.
 * \attention 1. A recording must be active.
 */
template <typename Fn, typename... Args>
  requires detail::object_factory<Fn, Args...>
inline auto named_static_op(std::string_view name, Fn, Args &&...args)
    -> Object<call_operator_return_t<Fn>> {
  return detail::record_object_op<Fn>(name, true, std::forward<Args>(args)...);
}

/**
 * \brief Records a factory for an object with static storage duration.
 * \code{.cpp}
 * template <typename Fn, typename... Args>
 *   requires detail::object_factory<Fn, Args...>
 * auto static_op(Fn factory, Args &&...args)
 *     -> Object<call_operator_return_t<Fn>>;
 * \endcode
 *
 * \param factory Stateless callable that constructs the object.
 * \param args Symbolic inputs to the factory.
 * \return The symbolic object, constructed once per materialized slot.
 * \attention 1. A recording must be active.
 */
template <typename Fn, typename... Args>
  requires detail::object_factory<Fn, Args...>
inline auto static_op(Fn, Args &&...args)
    -> Object<call_operator_return_t<Fn>> {
  return named_static_op(__PRETTY_FUNCTION__, Fn{},
                         std::forward<Args>(args)...);
}

template <typename Fn, typename... Args>
  requires(std::is_invocable_v<
               Fn, typename std::remove_cvref_t<Args>::runtime_type &...> &&
           std::is_empty_v<Fn> &&
           std::same_as<call_operator_return_t<Fn>, void>)
inline auto named_op(std::string_view name, Fn, Args &&...args) -> void {

  intr::Operation *op = intr::emit_op(jit::capture([](void *arg) noexcept {
    void **argv = static_cast<void **>(arg);
    auto tuple = [&]<size_t... Is>(std::index_sequence<Is...>) {
      return std::tuple<typename std::remove_cvref_t<Args>::runtime_type &...>{
          *static_cast<typename std::remove_cvref_t<Args>::runtime_type *>(
              argv[Is])...};
    }(std::index_sequence_for<Args...>{});
    std::apply(Fn{}, tuple);
  }));
  op->name = name;
  [&]<typename... FnArgs>(Types<FnArgs...>) {
    (
        [&]<typename FnArg, typename Arg>(Arg &&arg) {
          static_assert(
              std::is_lvalue_reference_v<FnArgs>,
              "flowlog::op requires all arguments to be lvalue references!");
          op->arguments.push_back(args._location());
          if constexpr (std::is_const_v<std::remove_reference_t<FnArg>>) {
            intr::reads_memory(op, arg._location());
          } else {
            intr::modifies_memory(op, arg._location());
          }
        }.template operator()<FnArgs, Args>(std::forward<Args>(args)),
        ...);
  }(call_operator_argument_types_t<Fn>{});
}

template <typename Fn, typename... Args>
  requires(std::is_invocable_v<
               Fn, typename std::remove_cvref_t<Args>::runtime_type &...> &&
           std::is_empty_v<Fn> &&
           !std::same_as<call_operator_return_t<Fn>, void>)
inline auto op(Fn &&, Args &&...args) -> Object<call_operator_return_t<Fn>> {
  return named_op<Fn, Args...>(__PRETTY_FUNCTION__, Fn{},
                               std::forward<Args>(args)...);
}

template <typename Fn, typename... Args>
  requires(std::is_invocable_v<
               Fn, typename std::remove_cvref_t<Args>::runtime_type &...> &&
           std::is_empty_v<Fn> &&
           std::same_as<call_operator_return_t<Fn>, void>)
inline auto op(Fn, Args &&...args) -> void {
  named_op<Fn, Args...>(__PRETTY_FUNCTION__, Fn{}, std::forward<Args>(args)...);
}

template <typename T> void discard(Object<T> obj) noexcept {
  intr::discard(obj._location());
}

inline void fork() noexcept { intr::task_fork(); }

inline jit::Dylib end() { return intr::end_ctx(); }

} // namespace strobe::flowlog
