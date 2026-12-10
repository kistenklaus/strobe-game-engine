#pragma once

#include "strobe/core/type_traits/call_operator_traits.hpp"
#include "strobe/core/type_traits/types.hpp"
#include "strobe/flowlog/frontend/frontend.hpp"
#include <array>
#include <bit>
#include <cassert>
#include <cstring>
#include <memory>
#include <type_traits>
#include <utility>

namespace strobe::flowlog::frontend {

template <typename T>
  requires std::is_object_v<T> && std::is_destructible_v<T>
type decl_type() noexcept {
  using Value = std::remove_cv_t<T>;

  std::optional<jit::FnCapture> destructor;
  if constexpr (!std::is_trivially_destructible_v<Value>) {
    destructor = jit::capture([](void *argument) noexcept {
      auto **argv = static_cast<void **>(argument);
      std::destroy_at(static_cast<Value *>(argv[0]));
    });
  }

  std::optional<jit::FnCapture> to_bool;
  if constexpr (requires(const Value &value) { static_cast<bool>(value); }) {
    to_bool = jit::capture([](void *argument) noexcept {
      auto **argv = static_cast<void **>(argument);
      const auto &value = *static_cast<const Value *>(argv[1]);
      std::construct_at(static_cast<bool *>(argv[0]), static_cast<bool>(value));
    });
  }

  return frontend::decl_type(sizeof(Value), alignof(Value), typeid(Value),
                             destructor, to_bool);
}

template <typename T>
  requires std::is_trivially_copyable_v<std::remove_reference_t<T>> &&
           std::is_trivially_destructible_v<std::remove_reference_t<T>> &&
           (!std::is_volatile_v<std::remove_reference_t<T>>) &&
           (!std::is_convertible_v<T, span<const std::byte>>)
literal decl_literal(T &&value) noexcept {
  using Value = std::remove_cvref_t<T>;
  return frontend::decl_literal(
      as_bytes(span<const Value>{std::addressof(value), 1}));
}

namespace detail {

template <typename Fn>
using call_operator_ref_t =
    std::conditional_t<call_operator_is_rvalue_ref_qualified_v<Fn>, Fn &&,
                       Fn &>;

template <typename Param>
inline constexpr bool constructs_location =
    std::is_pointer_v<Param> && std::is_object_v<std::remove_pointer_t<Param>>;

template <typename Param> reference argument_ref(location loc) noexcept {
  if constexpr (constructs_location<Param>) {
    return rvalue_ref(loc);
  } else if constexpr (std::is_const_v<std::remove_reference_t<Param>>) {
    return const_lvalue_ref(loc);
  } else {
    return lvalue_ref(loc);
  }
}

template <typename Param> decltype(auto) unpack_argument(void *arg) noexcept {
  if constexpr (constructs_location<Param>) {
    return static_cast<Param>(arg);
  } else {
    return *static_cast<std::remove_reference_t<Param> *>(arg);
  }
}

template <typename Fn, typename... Params, std::size_t... Indices>
instruction
emit(const Fn &fn, Types<Params...>, std::index_sequence<Indices...>,
     span<const location> arguments, std::string_view dname) noexcept {
  static_assert(
      std::is_void_v<call_operator_return_t<Fn>>,
      "Flowlog operations construct results through pointer parameters");
  static_assert(
      ((constructs_location<Params> ||
        (std::is_lvalue_reference_v<Params> &&
         std::is_object_v<std::remove_reference_t<Params>>)) &&
       ...),
      "Flowlog parameters must be pointers or lvalue references to objects");
  static_assert((0u + ... + constructs_location<Params>) <= 1,
                "Flowlog operations can construct at most one location");
  assert(arguments.size() == sizeof...(Params));

  constexpr bool store_closure =
      !std::is_empty_v<Fn> || !std::is_trivially_default_constructible_v<Fn>;
  constexpr std::size_t offset = store_closure ? 1 : 0;
  std::array<reference, sizeof...(Params) + offset> references;
  if constexpr (store_closure) {
    const auto bytes = as_bytes(span<const Fn>{std::addressof(fn), 1});
    references[0] = prvalue_ref(frontend::decl_literal(bytes));
  }
  ((references[Indices + offset] = argument_ref<Params>(arguments[Indices])),
   ...);

  auto capture = jit::capture([](void *argument) noexcept {
    auto **argv = static_cast<void **>(argument);
    auto closure = []([[maybe_unused]] void **argv) {
      if constexpr (store_closure) {
        std::array<std::byte, sizeof(Fn)> bytes;
        std::memcpy(bytes.data(), argv[0], bytes.size());
        return std::bit_cast<Fn>(bytes);
      } else {
        return Fn{};
      }
    }(argv);
    static_cast<call_operator_ref_t<Fn>>(closure)(
        unpack_argument<Params>(argv[Indices + offset])...);
  });
  return frontend::emit(capture, references, dname).first;
}

} // namespace detail

template <typename Fn>
  requires has_unique_call_operator<Fn> && std::is_trivially_copyable_v<Fn> &&
           std::is_trivially_destructible_v<Fn> && (!std::is_volatile_v<Fn>)
instruction emit(const Fn &fn, span<const location> arguments,
                 std::string_view dname = {}) noexcept {
  // Pointer parameters take storage for construction. References take live
  // objects.
  using Params = call_operator_argument_types_t<Fn>;
  return detail::emit(fn, Params{},
                      std::make_index_sequence<types_size_v<Params>>{},
                      arguments, dname);
}

} // namespace strobe::flowlog::frontend
