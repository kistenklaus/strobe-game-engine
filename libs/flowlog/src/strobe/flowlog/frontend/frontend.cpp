#include "strobe/flowlog/frontend/frontend.hpp"
#include "strobe/core/containers/hash_map.hpp"
#include "strobe/flowlog/compiler/compile.hpp"
#include "strobe/flowlog/frontend/intrinsics/rhi.hpp"
#include "strobe/flowlog/frontend/jit.hpp"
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
    auto *instruction = dsl.make_instruction(fn, std::move(arguments), dname);
    dsl.tokens.emplace_back(instruction);
    return instruction;
  }

  ast::DeviceObject *declare_device_object(ast::DeviceObjectKind kind) noexcept {
    auto *object = std::construct_at(
        static_cast<ast::DeviceObject *>(dsl.device_object_pool.allocate()),
        ast::DeviceObject{kind,
                          static_cast<uint32_t>(dsl.device_objects.size())});
    dsl.device_objects.push_back(object);
    return object;
  }

  void record_intrinsic(ast::Intrinsic::Payload payload) noexcept {
    auto *intrinsic = std::construct_at(
        static_cast<ast::Intrinsic *>(dsl.intrinsic_pool.allocate()),
        std::move(payload));
    dsl.intrinsics.push_back(intrinsic);
    dsl.tokens.emplace_back(intrinsic);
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

jit::Dylib end_frame(const Options &options) {
  ZoneScopedN("flowlog::frontend::end_frame");
  auto dsl = std::move(context().dsl);
  current_context.reset();
  return compiler::compile(std::move(dsl), options);
}

} // namespace frontend

namespace intrinsics {

buffer decl_buffer() noexcept {
  return context().declare_device_object(ast::DeviceObjectKind::Buffer);
}

cmdbuf decl_cmdbuf() noexcept {
  return context().declare_device_object(ast::DeviceObjectKind::CommandBuffer);
}

queue decl_queue() noexcept {
  return context().declare_device_object(ast::DeviceObjectKind::Queue);
}

timepoint decl_timepoint() noexcept {
  return context().declare_device_object(ast::DeviceObjectKind::Timepoint);
}

void bind_buffer(buffer buffer, frontend::location location) noexcept {
  context().record_intrinsic(ast::Intrinsic::BindBuffer{
      static_cast<const ast::DeviceObject *>(buffer),
      static_cast<ast::Location *>(location)});
}

void bind_buffer_descriptor(buffer buffer,
                            frontend::location descriptor) noexcept {
  context().record_intrinsic(ast::Intrinsic::BindBufferDescriptor{
      static_cast<const ast::DeviceObject *>(buffer),
      static_cast<ast::Location *>(descriptor)});
}

void bind_timepoint(timepoint timepoint, frontend::location location) noexcept {
  context().record_intrinsic(ast::Intrinsic::BindTimepoint{
      static_cast<const ast::DeviceObject *>(timepoint),
      static_cast<ast::Location *>(location)});
}

void discard_buffer(buffer buffer, frontend::location serial) noexcept {
  context().record_intrinsic(ast::Intrinsic::DiscardBuffer{
      static_cast<const ast::DeviceObject *>(buffer),
      static_cast<ast::Location *>(serial)});
}

frontend::location lifetime_of(buffer buffer) noexcept {
  auto result = frontend::decl_location(frontend::decl_type<lifetime>(),
                                        frontend::Storage::Auto);
  context().record_intrinsic(ast::Intrinsic::LifetimeOf{
      static_cast<const ast::DeviceObject *>(buffer),
      static_cast<ast::Location *>(result)});
  return result;
}

void buffer_access(cmdbuf cmd, buffer buffer, PipelineStage stage,
                   Access access) noexcept {
  context().record_intrinsic(ast::Intrinsic::BufferAccess{
      static_cast<const ast::DeviceObject *>(cmd),
      static_cast<const ast::DeviceObject *>(buffer), stage, access});
}

void queue_submit(queue queue, cmdbuf cmd, timepoint timepoint,
                  frontend::location serial) noexcept {
  context().record_intrinsic(ast::Intrinsic::QueueSubmit{
      static_cast<const ast::DeviceObject *>(queue),
      static_cast<const ast::DeviceObject *>(cmd),
      static_cast<const ast::DeviceObject *>(timepoint),
      static_cast<ast::Location *>(serial)});
}

void queue_wait(queue queue, timepoint timepoint) noexcept {
  context().record_intrinsic(ast::Intrinsic::QueueWait{
      static_cast<const ast::DeviceObject *>(queue),
      static_cast<const ast::DeviceObject *>(timepoint)});
}

timepoint queue_timeline(queue queue) {
  auto *result =
      context().declare_device_object(ast::DeviceObjectKind::Timepoint);
  context().record_intrinsic(ast::Intrinsic::QueueTimeline{
      static_cast<const ast::DeviceObject *>(queue), result});
  return result;
}

void fence_wait(timepoint timepoint, frontend::location serial) noexcept {
  context().record_intrinsic(ast::Intrinsic::FenceWait{
      static_cast<const ast::DeviceObject *>(timepoint),
      static_cast<ast::Location *>(serial)});
}

frontend::location barrier_at(cmdbuf cmd) {
  auto result = frontend::decl_location(frontend::decl_type<barrier_info>(),
                                        frontend::Storage::Auto);
  context().record_intrinsic(ast::Intrinsic::BarrierAt{
      static_cast<const ast::DeviceObject *>(cmd),
      static_cast<ast::Location *>(result)});
  return result;
}

} // namespace intrinsics
} // namespace strobe::flowlog
