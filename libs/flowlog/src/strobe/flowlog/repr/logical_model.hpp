#pragma once

#include "strobe/core/containers/vector.hpp"
#include "strobe/flowlog/repr/intr/block.hpp"
#include "strobe/flowlog/repr/intr/memory_location.hpp"
#include "strobe/flowlog/repr/intr/operation.hpp"
#include "strobe/flowlog/meta/model.hpp"
#include "strobe/flowlog/meta/relation.hpp"
#include <string_view>

namespace strobe::flowlog::repr::intr {

class LogicalModel {
public:
  explicit LogicalModel() noexcept
      : model(), op_happens_before(model.def<Operation, Operation>()),
        loop_carried(model.def<Operation, Operation, MemoryLocation>()),
        discarded_conflict(model.def<Operation, Operation, MemoryLocation>()),
        op_accesses(model.def<Operation, MemoryLocation>()),
        op_block(model.def<Operation, Block>()),
        op_lazy(model.def<Operation>()),
        block_once(model.def<Block>()), block_shutdown(model.def<Block>()),
        loc_static(model.def<MemoryLocation>()),
        op_once(model.def<Operation>()), op_static(model.def<Operation>()),
        op_shutdown(model.def<Operation>()),
        op_discards(model.def<Operation, MemoryLocation>()),
        op_sideeffect(model.def<Operation>()),
        recorded_op(model.def<Operation>()),
        recorded_loc(model.def<MemoryLocation>()),
        fork(model.def<Operation, Block>()),
        declared_static(model.def<Operation>()),
        op_result(model.def<Operation, MemoryLocation>()),
        op_destroys(model.def<Operation>()),
        loc_variant(model.def<MemoryLocation>()),
        loc_discard_on_submit_end(model.def<MemoryLocation>()),
        op_serializes_with(model.def<Operation, Operation>()),
        op_next(model.def<Operation, Operation>()), prev_op(nullptr),
        op_program_order(model.def<Operation, Operation>()),
        op_reads(model.def<Operation, MemoryLocation>()),
        op_writes(model.def<Operation, MemoryLocation>()),
        op_serialize(model.def<Operation, MemoryLocation>()), memory_index(0),
        current_fork(make_block()) {
    using meta::Any;

    { // ### Operation Order
      model.given([this](Any<Operation> a, Any<Operation> b,
                         Any<Operation> c) noexcept {
        op_program_order(a, b) |= op_next(a, b);
        op_program_order(a, c) |=
            op_program_order(a, b) && op_program_order(b, c);
      });
      model.given([this](Any<Operation> a, Any<Operation> b) noexcept {
        op_happens_before(a, b) |=
            op_program_order(a, b) && op_serializes_with(a, b);
      });
      model.given([this](Any<Operation> a, Any<Operation> b,
                         Any<Operation> c) noexcept {
        op_happens_before(a, c) |=
            op_happens_before(a, b) && op_happens_before(b, c);
      });
    }
    auto op_uses = model.def<Operation, MemoryLocation>();
    auto conflicts_on = model.def<Operation, Operation, MemoryLocation>();
    { // ### Serialize-Host-Accesses
      model.given([&](Any<Operation> op, Any<MemoryLocation> loc) noexcept {
        op_uses(op, loc) |= op_reads(op, loc);
        op_uses(op, loc) |= op_writes(op, loc);
        op_accesses(op, loc) |= op_uses(op, loc);
        op_accesses(op, loc) |= op_serialize(op, loc);
      });
      model.given([&](Any<Operation> a, Any<Operation> b,
                      Any<MemoryLocation> loc) noexcept {
        conflicts_on(a, b, loc) |= op_writes(a, loc) && op_accesses(b, loc);
        conflicts_on(a, b, loc) |= op_accesses(a, loc) && op_writes(b, loc);
        conflicts_on(a, b, loc) |= op_serialize(a, loc) && op_accesses(b, loc);
        conflicts_on(a, b, loc) |= op_accesses(a, loc) && op_serialize(b, loc);

        op_serializes_with(a, b) |= conflicts_on(a, b, loc);
      });
    }
    auto init_constructor = model.def<Operation>();
    { // ### Invariance
      auto loc_invariant = model.def<MemoryLocation>();
      auto op_pure = model.def<Operation>();
      auto has_variant_input = model.def<Operation>();

      model.given([&](Any<Operation> op) {
        op_pure(op) |= recorded_op(op) && !op_sideeffect(op);
      });
      model.given([&](Any<Operation> op, Any<MemoryLocation> loc) {
        has_variant_input(op) |= op_reads(op, loc) && loc_variant(loc);
        loc_variant(loc) |= op_result(op, loc) && op_sideeffect(op);
        loc_variant(loc) |= op_result(op, loc) && has_variant_input(op);
      });
      model.given([&](Any<MemoryLocation> loc) {
        loc_invariant(loc) |= recorded_loc(loc) && !loc_variant(loc);
      });
      model.given([&](Any<Operation> op, Any<MemoryLocation> loc) {
        init_constructor(op) |= op_pure(op) && op_result(op, loc) &&
                                loc_invariant(loc) && !has_variant_input(op);
        init_constructor(op) |= declared_static(op) && op_pure(op) &&
                                op_result(op, loc) && !has_variant_input(op);
      });
    }
    { // ### Storage Duration
      auto init_result = model.def<MemoryLocation>();
      model.given([&](Any<Operation> op) {
        op_once(op) |= init_constructor(op);
        op_static(op) |= op_once(op);
        op_static(op) |= declared_static(op);
        op_lazy(op) |= op_static(op) && !op_once(op);
      });
      model.given([&](Any<Operation> op, Any<MemoryLocation> loc) {
        init_result(loc) |= op_result(op, loc) && init_constructor(op);
        loc_static(loc) |= op_result(op, loc) && declared_static(op);
        loc_static(loc) |=
            init_result(loc) && op_uses(op, loc) && !init_constructor(op);
        op_once(op) |= op_destroys(op) && op_serialize(op, loc) &&
                       init_result(loc) && !loc_static(loc);
        op_once(op) |=
            op_discards(op, loc) && init_result(loc) && !loc_static(loc);
        op_shutdown(op) |=
            op_destroys(op) && op_serialize(op, loc) && loc_static(loc);
      });
      model.given([&](Any<MemoryLocation> loc) {
        loc_discard_on_submit_end(loc) |=
            recorded_loc(loc) && !loc_static(loc) && !init_result(loc);
      });
    }
    { // ### Loop-Carried Dependencies
      auto op_repeats = model.def<Operation>();
      auto discard_before = model.def<Operation, MemoryLocation>();
      auto discard_after = model.def<Operation, MemoryLocation>();

      model.given([&](Any<Operation> op) {
        op_repeats(op) |= recorded_op(op) && !op_static(op) && !op_shutdown(op);
      });
      model.given([&](Any<Operation> op, Any<Operation> marker,
                      Any<MemoryLocation> loc) {
        discard_before(op, loc) |= op_accesses(op, loc) &&
                                   op_discards(marker, loc) &&
                                   op_repeats(marker) &&
                                   op_program_order(marker, op);
        discard_after(op, loc) |= op_accesses(op, loc) &&
                                  op_discards(marker, loc) &&
                                  op_repeats(marker) &&
                                  op_program_order(op, marker);
      });
      model.given([&](Any<Operation> a, Any<Operation> b,
                      Any<MemoryLocation> loc) {
        const auto repeating_conflict =
            op_repeats(a) && op_repeats(b) && conflicts_on(a, b, loc);
        loop_carried(a, b, loc) |=
            repeating_conflict && !discard_after(a, loc) &&
            !discard_before(b, loc);
        discarded_conflict(a, b, loc) |=
            repeating_conflict && !loop_carried(a, b, loc);
      });
    }
    { // ### Block Assignment
      block_once(make_block()) |= true;
      block_shutdown(make_block()) |= true;
      model.given([this](Any<Operation> op, Any<Block> block) noexcept {
        op_block(op, block) |= op_once(op) && block_once(block);
        op_block(op, block) |= op_shutdown(op) && block_shutdown(block);
        op_block(op, block) |=
            fork(op, block) && !op_once(op) && !op_shutdown(op);
      });
    }
  }

  [[nodiscard]] MemoryLocation *
  make_memory(size_t size, size_t align, std::string_view name = {}) noexcept {
    auto *loc = model.let<MemoryLocation>(memory_index++, size, align, name);
    recorded_loc(loc) |= true;
    live_locations.push_back(loc);
    return loc;
  }

  [[nodiscard]] size_t memory_count() const noexcept { return memory_index; }

  [[nodiscard]] Operation *emit_op(jit::FnCapture fn) noexcept {
    auto *op = model.let<Operation>(operation_index++, fn);
    record_operation(op);
    return op;
  }

  [[nodiscard]] Operation *emit_noop() noexcept {
    auto *op = model.let<Operation>(operation_index++);
    op->name = "noop";
    record_operation(op);
    return op;
  }

  void reads_memory(Operation *op, MemoryLocation *loc) noexcept {
    op_reads(op, loc) |= true;
  };

  void writes_memory(Operation *op, MemoryLocation *loc) noexcept {
    op_writes(op, loc) |= true;
    op_sideeffect(op) |= true;
    loc_variant(loc) |= true;
  }

  void constructs_memory(Operation *op, MemoryLocation *loc) noexcept {
    op->returns = loc;
    op_writes(op, loc) |= true;
    op_result(op, loc) |= true;
  }

  void mark_static(Operation *op) noexcept {
    op->returns->storage = Storage::Static;
    declared_static(op) |= true;
  }

  void modifies_memory(Operation *op, MemoryLocation *loc) noexcept {
    reads_memory(op, loc);
    writes_memory(op, loc);
  }

  void serializes_memory(Operation *op, MemoryLocation *loc) noexcept {
    op_serialize(op, loc) |= true;
  }

  void mark_external(MemoryLocation *loc) noexcept {
    loc->external = true;
    loc->storage = Storage::Static;
    loc_variant(loc) |= true;
    loc_static(loc) |= true;
  }

  void emit_fork(bool weak) noexcept { current_fork = make_block(weak); }

  void emit_discard(MemoryLocation *loc) noexcept {
    auto *op = emit_noop();
    op->name = "discard";
    op->discards = loc;
    op_discards(op, loc) |= true;
  }

  void finalize() noexcept {
    // Classify the locations before adding their lifetime-end operations.
    Vector<bool> discard_at_end;
    discard_at_end.reserve(live_locations.size());
    for (MemoryLocation *loc : live_locations) {
      discard_at_end.push_back(*loc_discard_on_submit_end(loc));
    }

    for (size_t i = 0; i < live_locations.size(); ++i) {
      MemoryLocation *loc = live_locations[i];
      emit_fork(true);
      auto *op = !loc->external && loc->destructor.has_value()
                     ? emit_op(*loc->destructor)
                     : emit_noop();
      record_ordering_access(op, loc);
      if (!loc->external) {
        op_destroys(op) |= true;
      }
      if (discard_at_end[i]) {
        emit_discard(loc);
      }
    }
    live_locations.clear();
  }

public:
  meta::Model model;
  meta::Relation<Operation, Operation> op_happens_before;
  meta::Relation<Operation, Operation, MemoryLocation> loop_carried;
  meta::Relation<Operation, Operation, MemoryLocation> discarded_conflict;
  meta::Relation<Operation, MemoryLocation> op_accesses;
  meta::Relation<Operation, Block> op_block;
  meta::Relation<Operation> op_lazy;
  meta::Relation<Block> block_once;
  meta::Relation<Block> block_shutdown;
  meta::Relation<MemoryLocation> loc_static;

private:
  void record_ordering_access(Operation *op, MemoryLocation *loc) noexcept {
    op->arguments.push_back(loc);
    serializes_memory(op, loc);
  }

  Block *make_block(bool weak = false) noexcept {
    return model.let<Block>(block_index++, weak);
  }

  void record_operation(Operation *op) {
    recorded_op(op) |= true;
    if (prev_op != nullptr) {
      op_next(prev_op, op) |= true;
    }
    prev_op = op;
    fork(op, current_fork) |= true;
  }

  meta::Relation<Operation> op_once;
  meta::Relation<Operation> op_static;
  meta::Relation<Operation> op_shutdown;
  meta::Relation<Operation, MemoryLocation> op_discards;
  meta::Relation<Operation> op_sideeffect;
  meta::Relation<Operation> recorded_op;
  meta::Relation<MemoryLocation> recorded_loc;
  meta::Relation<Operation, Block> fork;
  meta::Relation<Operation> declared_static;
  meta::Relation<Operation, MemoryLocation> op_result;
  meta::Relation<Operation> op_destroys;
  meta::Relation<MemoryLocation> loc_variant;
  meta::Relation<MemoryLocation> loc_discard_on_submit_end;

  // ### Operation Order
  meta::Relation<Operation, Operation> op_serializes_with;
  meta::Relation<Operation, Operation> op_next;
  Operation *prev_op;
  meta::Relation<Operation, Operation> op_program_order;
  size_t operation_index = 0;

  // ### Host-Access
  meta::Relation<Operation, MemoryLocation> op_reads;
  meta::Relation<Operation, MemoryLocation> op_writes;
  meta::Relation<Operation, MemoryLocation> op_serialize;
  size_t memory_index;

  Vector<MemoryLocation *> live_locations;
  size_t block_index = 0;
  Block *current_fork;
};

} // namespace strobe::flowlog::repr::intr
