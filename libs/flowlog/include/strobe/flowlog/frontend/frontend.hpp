#pragma once

#include "strobe/core/containers/span.hpp"
#include "strobe/flowlog/frontend/storage.hpp"
#include "strobe/jit/dylib.hpp"
#include "strobe/jit/jit.hpp"
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <typeinfo>
#include <utility>

namespace strobe::flowlog {
struct Options;
}

namespace strobe::flowlog::frontend {

using location = void *;
using instruction = void *;
using literal = void *;
using type = void *;

using reference = void *;

void begin_frame() noexcept; // old flowlog::begin

literal decl_literal(span<const std::byte>) noexcept;

type decl_type(uint32_t size, uint32_t align, const std::type_info &info,
               std::optional<jit::FnCapture> dtor,
               std::optional<jit::FnCapture> toBool) noexcept;

location decl_location(type type, Storage storage,
                       std::string_view symbol = {}) noexcept;
Storage storage_of(location loc) noexcept;
std::string_view symbol_of(location loc) noexcept;
void set_symbol(location loc, std::string_view symbol) noexcept;

reference prvalue_ref(literal literal) noexcept;
reference lvalue_ref(location loc) noexcept;
reference const_lvalue_ref(location loc) noexcept;
reference rvalue_ref(location loc) noexcept; // constructor
// reference xvalue_ref(location loc) noexcept; // destructor

// order of calls to those functions matter
std::pair<instruction, location> emit(jit::FnCapture fn,
                                      span<const reference> arguments,
                                      std::string_view dname = {}) noexcept;
void discard(location loc) noexcept;

void begin() noexcept;
void end();
void fork() noexcept;

void when(location condition);
void otherwise();

void loop(location condition);

jit::Dylib end_frame(const Options &options);

} // namespace strobe::flowlog::frontend
