#pragma once

#include <cstdint>

namespace strobe::jit {

class BodyBuilder;
class Module;

namespace detail {

class ModuleImpl;

} // namespace detail

class Function {
public:
  Function() noexcept = default;

private:
  friend class BodyBuilder;
  friend class Module;
  friend class detail::ModuleImpl;

  Function(detail::ModuleImpl *owner, std::uint32_t id) noexcept
      : m_owner(owner), m_id(id) {}

  detail::ModuleImpl *m_owner{};
  std::uint32_t m_id{};
};

} // namespace strobe::jit
