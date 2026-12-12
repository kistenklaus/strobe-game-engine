#pragma once

#include "strobe/core/containers/vector.hpp"
#include "strobe/core/memory/monotonic_pool_allocator.hpp"
#include "strobe/flowlog/compiler/ast/instruction.hpp"
#include "strobe/flowlog/compiler/ast/intrinsic.hpp"
#include "strobe/flowlog/compiler/ast/literal.hpp"
#include "strobe/flowlog/compiler/ast/location.hpp"
#include "strobe/flowlog/compiler/ast/reference.hpp"
#include "strobe/jit/jit.hpp"
#include <cassert>
#include <cstdint>
#include <memory>
#include <optional>
#include <typeindex>
#include <utility>
#include <variant>

namespace strobe::flowlog::compiler {

enum class TokenKind {
  Instruction,
  Intrinsic,
  Begin,
  End,
  When,
  Otherwise,
  Loop,
  Fork,
};

class Token {
public:
  explicit Token(ast::Instruction *instruction) noexcept
      : m_repr(instruction) {}
  explicit Token(ast::Intrinsic *intrinsic) noexcept : m_repr(intrinsic) {}

  static Token begin() noexcept { return Token(Begin{}); }
  static Token end() noexcept { return Token(End{}); }
  static Token when(ast::Location *condition) noexcept {
    return Token(When{condition});
  }
  static Token otherwise() noexcept { return Token(Otherwise{}); }
  static Token loop(ast::Location *condition) noexcept {
    return Token(Loop{condition});
  }
  static Token fork() noexcept { return Token(Fork{}); }

  TokenKind kind() const noexcept {
    return static_cast<TokenKind>(m_repr.index());
  }

  ast::Instruction *instruction() const noexcept {
    assert(kind() == TokenKind::Instruction);
    return std::get<ast::Instruction *>(m_repr);
  }

  ast::Intrinsic *intrinsic() const noexcept {
    assert(kind() == TokenKind::Intrinsic);
    return std::get<ast::Intrinsic *>(m_repr);
  }

  ast::Location *condition() const noexcept {
    assert(kind() == TokenKind::When || kind() == TokenKind::Loop);
    if (const auto *when = std::get_if<When>(&m_repr)) {
      return when->condition;
    }
    return std::get<Loop>(m_repr).condition;
  }

private:
  struct Begin {};
  struct End {};
  struct When {
    ast::Location *condition;
  };
  struct Otherwise {};
  struct Loop {
    ast::Location *condition;
  };
  struct Fork {};

  // The alternatives follow the order of TokenKind.
  using Repr = std::variant<ast::Instruction *, ast::Intrinsic *, Begin, End,
                            When, Otherwise, Loop, Fork>;

  explicit Token(Repr repr) noexcept : m_repr(repr) {}

  Repr m_repr;
};

struct Type {
  uint32_t size;
  uint32_t align;
  std::type_index info;
  std::optional<jit::FnCapture> destructor;
  std::optional<jit::FnCapture> to_bool;
};

struct LocationDecl {
  ast::Location *location;
  Type *type;
};

struct DSL {
  DSL() = default;
  DSL(DSL &&) = default;
  DSL &operator=(DSL &&) = delete;

  ~DSL() {
    for (ast::Instruction *instruction : instructions) {
      std::destroy_at(instruction);
    }
    for (ast::Intrinsic *intrinsic : intrinsics) {
      std::destroy_at(intrinsic);
    }
    for (ast::Literal *literal : literals) {
      std::destroy_at(literal);
    }
    for (const LocationDecl &decl : locations) {
      std::destroy_at(decl.location);
    }
    for (Type *type : types) {
      std::destroy_at(type);
    }
  }

  template <typename... Args> ast::Instruction *make_instruction(Args &&...args) {
    auto *instruction = std::construct_at(
        static_cast<ast::Instruction *>(instruction_pool.allocate()),
        static_cast<std::uint32_t>(instructions.size()),
        std::forward<Args>(args)...);
    instructions.push_back(instruction);
    return instruction;
  }

  Vector<Token> tokens;

  MonotonicPoolResource<sizeof(Type), alignof(Type)> type_pool;
  MonotonicPoolResource<sizeof(ast::Location), alignof(ast::Location)>
      location_pool;
  MonotonicPoolResource<sizeof(ast::Instruction), alignof(ast::Instruction)>
      instruction_pool;
  MonotonicPoolResource<sizeof(ast::Intrinsic), alignof(ast::Intrinsic)>
      intrinsic_pool;
  MonotonicPoolResource<sizeof(ast::DeviceObject), alignof(ast::DeviceObject)>
      device_object_pool;
  MonotonicPoolResource<sizeof(ast::Literal), alignof(ast::Literal)>
      literal_pool;
  MonotonicPoolResource<sizeof(ast::Reference), alignof(ast::Reference)>
      reference_pool;

  // These lists also track the objects whose destructors run with the DSL.
  Vector<Type *> types;
  Vector<LocationDecl> locations;
  Vector<ast::Instruction *> instructions;
  Vector<ast::Intrinsic *> intrinsics;
  Vector<ast::Literal *> literals;

  Vector<ast::DeviceObject *> device_objects;
};

} // namespace strobe::flowlog::compiler
