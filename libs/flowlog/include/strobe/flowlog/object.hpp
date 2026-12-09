#pragma once

#include "strobe/flowlog/frontend/jit.hpp"
#include <array>
#include <cstring>
#include <string_view>
#include <type_traits>

namespace strobe::flowlog {

using Storage = frontend::Storage;

template <typename T> class Object {
public:
  using runtime_type = T;

  static Object _from_location(frontend::location loc) noexcept {
    return Object(loc, Handle{});
  }

  Object(T value, std::string_view name = {})
    requires(std::is_trivially_copyable_v<T> &&
             std::is_trivially_destructible_v<T>)
      : m_location(frontend::decl_location(frontend::decl_type<T>(),
                                           Storage::Auto, name)) {
    const auto copy = jit::capture([](void *argument) noexcept {
      auto **argv = static_cast<void **>(argument);
      std::memcpy(argv[0], argv[1], sizeof(T));
    });
    const auto bytes = as_bytes(span<const T>{std::addressof(value), 1});
    const std::array args{frontend::rvalue_ref(m_location),
                          frontend::prvalue_ref(frontend::decl_literal(bytes))};
    frontend::emit(copy, args, name);
  }

  frontend::location _location() const noexcept { return m_location; }

  void _name(std::string_view name) noexcept {
    frontend::set_symbol(m_location, name);
  }

  std::string_view _name() const noexcept {
    return frontend::symbol_of(m_location);
  }

  Storage storage() const noexcept { return frontend::storage_of(m_location); }

private:
  struct Handle {};
  Object(frontend::location loc, Handle) noexcept : m_location(loc) {}

  frontend::location m_location;
};

} // namespace strobe::flowlog
