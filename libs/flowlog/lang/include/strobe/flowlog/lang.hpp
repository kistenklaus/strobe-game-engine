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

inline void begin() {
  intr::begin_ctx();
  intr::task_fork();
}

template <typename T> Object<T> external(std::string_view name) {
  intr::MemoryLocation *loc = intr::make_memory(sizeof(T), alignof(T), name);
  loc->external = true;

  intr::Operation *op = intr::emit_noop();
  op->tag = intr::OperationTag::LifetimeBegin;
  op->arguments.push_back(loc);
  intr::modifies_memory(op, loc);
  loc->begin = op;

  return Object<T>{loc};
}

template <typename Fn, typename... Args>
  requires(std::is_invocable_v<
               Fn, typename std::remove_cvref_t<Args>::runtime_type &...> &&
           std::is_empty_v<Fn> &&
           !std::same_as<call_operator_return_t<Fn>, void>)
inline auto named_op(std::string_view name, Fn, Args &&...args)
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
  op->tag = intr::OperationTag::LifetimeBegin;
  op->name = name;

  using return_type = call_operator_return_t<Fn>;
  intr::MemoryLocation *return_loc =
      intr::make_memory(sizeof(return_type), alignof(return_type),
                        fmt::format("_call_operator_return_t<{}>", op->name));
  return_loc->begin = op;

  if constexpr (!std::is_trivially_destructible_v<return_type>) {
    return_loc->destructor = jit::capture([](void *arg) noexcept {
      void **argv = static_cast<void **>(arg);
      auto *ptr = static_cast<return_type *>(argv[0]);
      std::destroy_at(ptr);
    });
  }

  op->arguments.push_back(return_loc);
  intr::writes_memory(op, return_loc);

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
  return Object<return_type>{return_loc};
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

inline void fork() noexcept { intr::task_fork(); }

inline jit::Dylib end() { return intr::end_ctx(); }

} // namespace strobe::flowlog
