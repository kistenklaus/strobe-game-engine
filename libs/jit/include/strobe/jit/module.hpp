#pragma once

#include "strobe/jit/dylib.hpp"
#include "strobe/jit/function.hpp"
#include "strobe/jit/jit.hpp"
#include <cstddef>
#include <cstdint>
#include <fmt/ostream.h>
#include <functional>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>

#ifdef alloca
#undef alloca
#endif

namespace strobe::jit {

namespace detail {

class ModuleImpl;

} // namespace detail

/**
 * \brief Selects the visibility of a generated function.
 * \code{.cpp}
 * enum class Linkage : std::uint8_t {
 *   External,
 *   Internal,
 * };
 * \endcode
 */
enum class Linkage : std::uint8_t {
  /**
   * \brief Exports the generated function from the compiled dynamic library.
   * \code{.cpp}
   * External,
   * \endcode
   */
  External,

  /**
   * \brief Keeps the generated function private to the compiled module.
   * \code{.cpp}
   * Internal,
   * \endcode
   */
  Internal,
};

class Pointer {
public:
  Pointer() noexcept = default;

  friend Pointer operator+(Pointer lhs, std::size_t offset) noexcept;

private:
  friend class BodyBuilder;
  friend class Module;
  friend class detail::ModuleImpl;

  Pointer(detail::ModuleImpl *owner, std::uint32_t id,
          std::size_t offset = 0) noexcept
      : m_owner(owner), m_id(id), m_offset(offset) {}

  detail::ModuleImpl *m_owner{};
  std::uint32_t m_id{};
  std::size_t m_offset{};
};

class BodyBuilder {
public:
  Pointer alloca(std::size_t size, std::size_t alignment) noexcept;

  void copy(Pointer destination, Pointer source, std::size_t size,
            std::size_t destination_alignment,
            std::size_t source_alignment) noexcept;

  template <typename T>
    requires std::is_trivially_copyable_v<T>
  void copy(Pointer destination, Pointer source) noexcept {
    copy(destination, source, sizeof(T), alignof(T), alignof(T));
  }

  /**
   * \brief Stores a pointer, function address, or trivially copyable value.
   * \code{.cpp}
   * void store(Pointer destination, Pointer value) noexcept;
   * void store(Pointer destination, Function function) noexcept;
   *
   * template <typename T>
   *   requires std::is_trivially_copyable_v<T>
   * void store(Pointer destination, const T &value) noexcept;
   *
   * void store(Pointer destination, void *data, size_t size,
   *            size_t alignment);
   * \endcode
   *
   * \param destination The generated address to write to.
   * \param value The pointer or trivially copyable value to store.
   * \param function The generated function whose address is stored.
   * \param data The bytes to copy into the generated destination.
   * \param size The number of bytes to copy from \p data.
   * \param alignment The required alignment of the stored value.
   * \attention 1. The destination must refer to writable storage large enough
   * to contain the selected value.
   */
  void store(Pointer destination, Pointer value) noexcept;
  void store(Pointer destination, Function function) noexcept;

  template <typename T>
    requires std::is_trivially_copyable_v<T>
  void store(Pointer destination, const T &value) noexcept {
    storeBytes(destination, &value, sizeof(T), alignof(T));
  }

  void store(Pointer destination, void *data, size_t size, size_t alignment) {
    storeBytes(destination, data, size, alignment);
  }

  void call(FnCapture function, Pointer argument) noexcept;
  void call(Function function, Pointer argument) noexcept;

  /**
   * \brief Calls the function selected by an index and ends the current body.
   * \code{.cpp}
   * void switch_call(Pointer selector, std::span<const Function> cases,
   *                  Pointer argument) noexcept;
   * \endcode
   *
   * \param selector Address of the aligned, zero-based uint32_t index.
   * \param cases Functions in index order. An out-of-range index returns
   * without calling a function.
   * \param argument Argument passed to the selected function.
   * \attention 1. The functions must belong to this module.
   * \attention 2. This must be the last operation emitted in the body.
   */
  void switch_call(Pointer selector, std::span<const Function> cases,
                   Pointer argument) noexcept;

private:
  friend class Module;

  BodyBuilder(detail::ModuleImpl *owner, std::uint32_t function_id) noexcept
      : m_owner(owner), m_function_id(function_id) {}

  Pointer argument() const noexcept;

  void storeBytes(Pointer destination, const void *data, std::size_t size,
                  std::size_t alignment) noexcept;

  detail::ModuleImpl *m_owner{};
  std::uint32_t m_function_id{};
};

class Module {
public:
  Module() noexcept;
  Module(const Module &) = delete;
  Module &operator=(const Module &) = delete;
  Module(Module &&other) noexcept;
  Module &operator=(Module &&other) noexcept;
  ~Module() noexcept;

  /**
   * \brief Defines a generated function with a single `void *` argument.
   * \code{.cpp}
   * template <typename BodyFn>
   * Function def(std::string_view name, BodyFn &&body) noexcept;
   *
   * template <typename BodyFn>
   * Function def(std::string_view name, Linkage linkage,
   *              BodyFn &&body) noexcept;
   * \endcode
   *
   * \param name The symbol name assigned to the generated function.
   * \param linkage Whether the function is exported or private to the module.
   * \param body A callable that emits the function body.
   * \return A handle to the generated function.
   * \attention 1. Function names must be non-empty and unique within the
   * module. The name __strobe_jit_shutdown is reserved for strobe-jit.
   */
  template <typename BodyFn>
  Function def(std::string_view name, BodyFn &&body) noexcept {
    return def(name, Linkage::External, std::forward<BodyFn>(body));
  }

  template <typename BodyFn>
  Function def(std::string_view name, Linkage linkage, BodyFn &&body) noexcept {
    BodyBuilder builder = beginDefinition(name, linkage);
    std::invoke(std::forward<BodyFn>(body), builder, builder.argument());
    return finishDefinition(builder);
  }

  Pointer constant(const void *data, std::size_t size,
                   std::size_t alignment) noexcept;
  Pointer storage(std::size_t size, std::size_t alignment) noexcept;

  /**
   * \brief Registers a generated function to run when the dylib is loaded.
   * \code{.cpp}
   * void on_load(Function function) noexcept;
   * \endcode
   *
   * \param function A generated function to invoke with a null argument.
   * \attention 1. This operation may be called at most once for a module.
   * \attention 2. The function must belong to this module.
   * \attention 3. The function runs once for each successful dynamic-library
   * load and must not depend on a caller-provided runtime argument.
   */
  void on_load(Function function) noexcept;

  /**
   * \brief Registers a generated function to run before a LoadedDylib closes
   * its library handle.
   * \code{.cpp}
   * void on_unload(Function function) noexcept;
   * \endcode
   *
   * \param function A generated function to invoke with a null argument.
   * \attention 1. This operation may be called at most once for a module.
   * \attention 2. The function must belong to this module.
   * \attention 3. The caller must finish all work using the loaded instance
   * before releasing it.
   */
  void on_unload(Function function) noexcept;

  Dylib compile() const;

private:
  BodyBuilder beginDefinition(std::string_view name, Linkage linkage) noexcept;
  Function finishDefinition(BodyBuilder &builder) noexcept;

  detail::ModuleImpl *m_internal{};
};

} // namespace strobe::jit
