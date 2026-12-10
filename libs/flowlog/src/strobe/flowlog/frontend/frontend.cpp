#include "strobe/flowlog/frontend/frontend.hpp"
#include "strobe/core/containers/hash_map.hpp"
#include "strobe/flowlog/compiler/compile.hpp"
#include <cassert>
#include <memory>
#include <optional>
#include <span>
#include <typeindex>
#include <utility>

namespace strobe::flowlog {
namespace {

struct Context {
  compiler::DSL dsl;
  HashMap<std::type_index, compiler::Type *> types;

  ast::Instruction *record_instruction(std::optional<jit::FnCapture> fn,
                                       Vector<ast::Reference> arguments,
                                       std::string_view dname = {}) {
    auto *instruction = std::construct_at(
        static_cast<ast::Instruction *>(dsl.instruction_pool.allocate()),
        static_cast<uint32_t>(dsl.instructions.size()), fn,
        std::move(arguments), dname);
    dsl.instructions.push_back(instruction);
    dsl.tokens.emplace_back(instruction);
    return instruction;
  }
};

thread_local std::optional<Context> current_context;

Context &context() noexcept {
  assert(current_context.has_value());
  return *current_context;
}

ast::Reference *record_reference(ast::Reference reference) noexcept {
  auto &pool = context().dsl.reference_pool;
  return std::construct_at(static_cast<ast::Reference *>(pool.allocate()),
                           reference);
}

} // namespace

namespace frontend {

void begin_frame() noexcept {
  assert(!current_context.has_value());
  current_context.emplace();
}

literal decl_literal(span<const std::byte> bytes) noexcept {
  auto &dsl = context().dsl;
  auto *literal = std::construct_at(
      static_cast<ast::Literal *>(dsl.literal_pool.allocate()),
      std::span<const std::byte>{bytes.data(), bytes.size()});
  dsl.literals.push_back(literal);
  return literal;
}

type decl_type(uint32_t size, uint32_t align, const std::type_info &info,
               std::optional<jit::FnCapture> dtor,
               std::optional<jit::FnCapture> to_bool) noexcept {
  auto &ctx = context();
  const std::type_index key(info);
  auto [it, inserted] = ctx.types.try_emplace(key, nullptr);
  auto &type = (*it).second;
  if (inserted) {
    type = std::construct_at(
        static_cast<compiler::Type *>(ctx.dsl.type_pool.allocate()),
        compiler::Type{size, align, key, dtor, to_bool});
    ctx.dsl.types.push_back(type);
  }
  return type;
}

location decl_location(type type, Storage storage,
                       std::string_view symbol) noexcept {
  assert(storage != Storage::External || !symbol.empty());
  auto &dsl = context().dsl;
  auto *declared_type = static_cast<compiler::Type *>(type);
  auto *location = std::construct_at(
      static_cast<ast::Location *>(dsl.location_pool.allocate()),
      static_cast<uint32_t>(dsl.locations.size()), declared_type->size,
      declared_type->align, symbol, storage);
  dsl.locations.push_back(compiler::LocationDecl{location, declared_type});
  return location;
}

Storage storage_of(location loc) noexcept {
  return static_cast<const ast::Location *>(loc)->storage();
}

std::string_view symbol_of(location loc) noexcept {
  return static_cast<const ast::Location *>(loc)->symbol();
}

void set_symbol(location loc, std::string_view symbol) noexcept {
  static_cast<ast::Location *>(loc)->symbol(symbol);
}

reference prvalue_ref(literal literal) noexcept {
  return record_reference(
      ast::Reference{static_cast<ast::Literal *>(literal), ast::Access::Read});
}

reference lvalue_ref(location loc) noexcept {
  return record_reference(
      ast::Reference{static_cast<ast::Location *>(loc),
                     ast::Access::Read | ast::Access::Write});
}

reference const_lvalue_ref(location loc) noexcept {
  return record_reference(
      ast::Reference{static_cast<ast::Location *>(loc), ast::Access::Read});
}

reference rvalue_ref(location loc) noexcept {
  return record_reference(ast::Reference{static_cast<ast::Location *>(loc),
                                         ast::Access::Constructs});
}

std::pair<instruction, location> emit(jit::FnCapture fn,
                                      span<const reference> arguments,
                                      std::string_view dname) noexcept {
  Vector<ast::Reference> operands;
  operands.reserve(arguments.size());
  ast::Location *result = nullptr;
  for (reference argument : arguments) {
    const auto &operand = *static_cast<const ast::Reference *>(argument);
    if ((operand.access() & ast::Access::Constructs) != 0u) {
      assert(result == nullptr);
      result = operand.location();
    }
    operands.push_back(operand);
  }
  return {context().record_instruction(fn, std::move(operands), dname), result};
}

void discard(location loc) noexcept {
  Vector<ast::Reference> operands;
  operands.emplace_back(static_cast<ast::Location *>(loc),
                        ast::Access::Discards);
  context().record_instruction(std::nullopt, std::move(operands));
}

void begin() noexcept {
  context().dsl.tokens.push_back(compiler::Token::begin());
}

void end() { context().dsl.tokens.push_back(compiler::Token::end()); }

void fork() noexcept {
  context().dsl.tokens.push_back(compiler::Token::fork());
}

void when(location condition) {
  context().dsl.tokens.push_back(
      compiler::Token::when(static_cast<ast::Location *>(condition)));
}

void otherwise() {
  context().dsl.tokens.push_back(compiler::Token::otherwise());
}

void loop(location condition) {
  context().dsl.tokens.push_back(
      compiler::Token::loop(static_cast<ast::Location *>(condition)));
}

jit::Dylib end_frame(std::uint32_t pipeline_depth) {
  ZoneScopedN("flowlog::frontend::end_frame");
  auto dsl = std::move(context().dsl);
  current_context.reset();
  return compiler::compile(std::move(dsl), pipeline_depth);
}

} // namespace frontend
} // namespace strobe::flowlog
