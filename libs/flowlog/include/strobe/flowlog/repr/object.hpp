#pragma once

#include "strobe/flowlog/repr/intr/intr.hpp"
#include "strobe/flowlog/repr/intr/memory_location.hpp"
#include "strobe/jit/jit.hpp"
#include <cstddef>
#include <type_traits>

namespace strobe::flowlog::repr {

template <typename T> class Object {
public:
  using runtime_type = T;
  explicit Object(intr::MemoryLocation *loc) noexcept : m_location(loc) {}

  Object(std::nullptr_t, std::string_view name = {})
    requires std::is_pointer_v<T>
      : Object(static_cast<T>(nullptr), name) {}

  Object(T const_value, std::string_view name = {})
    requires(std::is_trivially_copyable_v<T> &&
             std::is_trivially_destructible_v<T>)
      : m_location(intr::make_memory(sizeof(T), alignof(T), name)) {
    intr::Operation *op = intr::emit_op(jit::capture([](void *arg) noexcept {
      void **argv = static_cast<void **>(arg);
      void *loc = argv[0];
      void *bytes = argv[1];
      std::memcpy(loc, bytes, sizeof(T));
    }));
    op->name = fmt::format("construct-{}", name);
    Vector<std::byte> init{sizeof(const_value)};
    std::memcpy(init.data(), &const_value, sizeof(const_value));
    op->arguments.push_back(m_location);
    op->arguments.push_back(init);
    intr::constructs_memory(op, m_location);
  }

  intr::MemoryLocation *_location() const noexcept { return m_location; };

  void _name(std::string_view name) noexcept { m_location->name = name; }

  std::string_view _name() const noexcept { return m_location->name; }

  intr::Storage storage() const noexcept {
    return m_location->storage;
  }

private:
  intr::MemoryLocation *m_location;
};

} // namespace strobe::flowlog::repr
