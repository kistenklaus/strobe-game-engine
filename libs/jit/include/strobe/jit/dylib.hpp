#pragma once

#include "strobe/jit/jit.hpp"

#include <cstddef>
#include <filesystem>
#include <span>
#include <string_view>

namespace strobe::jit {

namespace detail {

class DylibImpl;
class LoadedDylibImpl;

} // namespace detail

class LoadedDylib;

class Dylib {
public:
  static Dylib load(const std::filesystem::path &path);

  Dylib(const Dylib &) = delete;
  Dylib &operator=(const Dylib &) = delete;
  Dylib(Dylib &&other) noexcept;
  Dylib &operator=(Dylib &&other) noexcept;
  ~Dylib() noexcept;

  void write(const std::filesystem::path &path) const;

  std::span<const std::byte> bytes() const noexcept;

  LoadedDylib open() const;

private:
  explicit Dylib(detail::DylibImpl *internal) noexcept;

  detail::DylibImpl *m_internal{};
};

class LoadedDylib {
public:
  LoadedDylib(const LoadedDylib &) = delete;
  LoadedDylib &operator=(const LoadedDylib &) = delete;
  LoadedDylib(LoadedDylib &&other) noexcept;
  LoadedDylib &operator=(LoadedDylib &&other) noexcept;
  ~LoadedDylib() noexcept;

  native_function get(std::string_view symbol_name) const;

private:
  friend class Dylib;

  explicit LoadedDylib(detail::LoadedDylibImpl *internal) noexcept;

  detail::LoadedDylibImpl *m_internal{};
};

} // namespace strobe::jit
