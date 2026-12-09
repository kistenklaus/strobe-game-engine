#pragma once

#include "strobe/flowlog/frontend/storage.hpp"
#include <cstdint>
#include <string>
#include <string_view>

namespace strobe::flowlog::ast {

class Instruction;

class Location {
public:
  Location(std::uint32_t index, std::uint32_t size, std::uint32_t align,
           std::string_view symbol = {},
           frontend::Storage storage = frontend::Storage::Auto)
      : m_index(index), m_size(size), m_align(align), m_symbol(symbol),
        m_storage(storage) {}

  std::uint32_t index() const noexcept { return m_index; }
  std::uint32_t size() const noexcept { return m_size; }
  std::uint32_t align() const noexcept { return m_align; }

  std::string_view symbol() const noexcept { return m_symbol; }
  void symbol(std::string_view name) noexcept { m_symbol = name; }
  // void dname(std::string_view name) { m_debugName = name; }

  frontend::Storage storage() const noexcept { return m_storage; }
  // void storage(Storage storage) noexcept { m_storage = storage; }

  Instruction *constructor() const noexcept { return m_constructor; }
  // void constructor(Instruction *constructor) noexcept {
  //   m_constructor = constructor;
  // }

  Instruction *destructor() const noexcept { return m_destructor; }
  // void destructor(Instruction *destructor) noexcept {
  //   m_destructor = destructor;
  // }

private:
  std::uint32_t m_index;
  std::uint32_t m_size;
  std::uint32_t m_align;
  std::string m_symbol;
  frontend::Storage m_storage;
  Instruction *m_constructor = nullptr;
  Instruction *m_destructor = nullptr;
};

} // namespace strobe::flowlog::ast
