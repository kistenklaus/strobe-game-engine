#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>
namespace strobe::jit {

class BodyBuilder;

using native_function = void (*)(void *) noexcept;

template <typename Fn>
concept jittable_fn =
    std::is_empty_v<Fn> && std::is_trivially_default_constructible_v<Fn> &&
    std::is_nothrow_invocable_r_v<void, Fn, void *>;

template <jittable_fn Fn>
[[gnu::used]] [[gnu::section("strobe_jit_entries")]]
static void thunk(void *arg) noexcept {
  Fn{}(arg);
}

namespace detail {

class ModuleImpl;

struct EmbeddedModule {
  const std::byte *data;
  size_t size;
};

struct FnDescriptor {
  native_function native;
  const EmbeddedModule *module;
  uint32_t function_index;
};

template <jittable_fn Fn>
[[gnu::used]] [[gnu::section("strobe_jit_descriptors")]]
static constinit FnDescriptor descriptor{
    .native = &thunk<Fn>,
    .module = nullptr,
    .function_index = 0,
};

} // namespace detail

class FnCapture {
public:
  explicit FnCapture(const detail::FnDescriptor *descriptor) noexcept
      : m_descriptor(descriptor) {}
  void operator()(void *argument) const noexcept {
    m_descriptor->native(argument);
  }

private:
  friend class BodyBuilder;
  friend class detail::ModuleImpl;

  const detail::FnDescriptor *m_descriptor;
};

template <jittable_fn Fn> FnCapture capture(Fn) noexcept {
  return FnCapture{&detail::descriptor<Fn>};
}

} // namespace strobe::jit
