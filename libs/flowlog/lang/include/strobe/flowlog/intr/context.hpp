#pragma once

#include "strobe/core/containers/hash_map.hpp"
#include "strobe/flowlog/intr/constant.hpp"
#include "strobe/flowlog/intr/memory_location.hpp"
#include "strobe/flowlog/intr/operation.hpp"
#include "strobe/flowlog/intr/task.hpp"
#include "strobe/flowlog/model.hpp"
#include "strobe/flowlog/relation.hpp"

namespace strobe::flowlog::intr {

class Context {
public:
  explicit Context() noexcept
      : model(),                                                 //
                                                                 //
        op_next(model.def<Operation, Operation>()),              //
        prev_op(nullptr),                                        //
        op_program_order(model.def<Operation, Operation>()),     //
        op_serializes_with(model.def<Operation, Operation>()),   //
        op_happens_before(model.def<Operation, Operation>()),    //
                                                                 //
        op_reads(model.def<Operation, MemoryLocation>()),        //
        op_writes(model.def<Operation, MemoryLocation>()),       //
        memory_index(0),                                         //
                                                                 //
        const_initalized(model.def<MemoryLocation, Constant>()), //
                                                                 //
        task_entry_before(model.def<Task, Operation>()),         //
        task_entry_after(model.def<Task, Operation>()),          //
        weak_task(model.def<Task>()),                            //
        task(model.def<Task>()),                                 //
        task_contains(model.def<Task, Operation>()),             //
        task_happens_before(model.def<Task, Task>()),            //
        task_dependency(model.def<Task, Task>()),                //
        inter_submit_happens_before(model.def<Task, Task>()),    //
        inter_submit_dependency(model.def<Task, Task>()),        //
        pending_task_entry(nullptr),                            //
        pending_task_entry_weak(false)

  {
    { // ### Operation Order
      model.given([this](Any<Operation> a, Any<Operation> b,
                         Any<Operation> c) noexcept {
        op_program_order(a, b) |= op_next(a, b);
        op_program_order(a, c) |=
            op_program_order(a, b) && op_program_order(b, c);
      });
      model.given([this](Any<Operation> a, Any<Operation> b) noexcept {
        op_serializes_with(a, b) = op_serializes_with(b, a);
      });
      model.given([this](Any<Operation> a, Any<Operation> b,
                         Any<Operation> c) noexcept {
        op_happens_before(a, b) |=
            op_program_order(a, b) && op_serializes_with(a, b);
        op_happens_before(a, c) |=
            op_happens_before(a, b) && op_happens_before(b, c);
      });
    }
    { // ### Serialize-Host-Accesses
      model.given([this](Any<Operation> a, Any<Operation> b,
                         Any<MemoryLocation> loc) noexcept {
        op_serializes_with(a, b) |= op_reads(a, loc) && op_writes(b, loc);
        op_serializes_with(a, b) |= op_writes(a, loc) && op_reads(b, loc);
        op_serializes_with(a, b) |= op_writes(a, loc) && op_writes(b, loc);
      });
    }
    { // ### Task placement and dependencies

      auto task_entry = model.def<Task, Operation>();
      {
        auto task_entry_before_at = model.def<Operation>();
        model.given([&](Any<Task> task, Any<Operation> op) {
          task_entry_before_at(op) |= task_entry_before(task, op);
        });
        model.given([&](Any<Task> task, Any<Operation> a, Any<Operation> b) {
          task_entry(task, a) |= task_entry_before(task, a);
          task_entry(task, b) |= task_entry_after(task, a) && op_next(a, b) &&
                                 !task_entry_before_at(b);
        });
      }

      auto task_entry_contains = model.def<Task, Operation>();
      {
        auto task_entry_at = model.def<Operation>();
        model.given([&](Any<Task> task, Any<Operation> op) {
          task_entry_at(op) |= task_entry(task, op);
        });
        auto task_entry_between = model.def<Operation, Operation>();

        model.given([&](Any<Operation> a, Any<Operation> b, Any<Operation> c,
                        Any<Task> task) {
          task_entry_between(a, b) |= op_program_order(a, c) &&
                                      op_program_order(c, b) &&
                                      task_entry(task, c);
        });

        model.given(
            [&](Any<Task> task, Any<Operation> begin, Any<Operation> end) {
              task_entry_contains(task, begin) |= task_entry(task, begin);

              task_entry_contains(task, end) |=
                  task_entry(task, begin) && op_program_order(begin, end) &&
                  !task_entry_between(begin, end) && !task_entry_at(end);
            });
      }

      auto task_entry_program_order = model.def<Task, Task>();
      model.given(
          [&](Any<Task> a, Any<Task> b, Any<Operation> x, Any<Operation> y) {
            task_entry_program_order(a, b) |=
                task_entry(a, x) && task_entry(b, y) && op_program_order(x, y);
          });

      auto task_entry_unequal = model.def<Task, Task>();
      model.given([&](Any<Task> a, Any<Task> b) {
        task_entry_unequal(a, b) |= task_entry_program_order(a, b);
        task_entry_unequal(a, b) |= task_entry_program_order(b, a);
      });

      auto task_entry_happens_before = model.def<Task, Task>();
      model.given(
          [&](Any<Task> a, Any<Task> b, Any<Operation> x, Any<Operation> y) {
            task_entry_happens_before(a, b) |=
                task_entry_program_order(a, b) && task_entry_contains(a, x) &&
                task_entry_contains(b, y) && op_happens_before(x, y);
          });
      model.given([&](Any<Task> a, Any<Task> b, Any<Task> c) {
        task_entry_happens_before(a, c) |=
            task_entry_happens_before(a, b) && task_entry_happens_before(b, c);
      });

      auto task_entry_sequenced_between = model.def<Task, Task>();

      model.given([&](Any<Task> a, Any<Task> b, Any<Task> c) {
        task_entry_sequenced_between(a, b) |=
            task_entry_happens_before(a, c) && task_entry_happens_before(c, b);
      });

      auto task_entry_immediately_happens_before = model.def<Task, Task>();

      model.given([&](Any<Task> a, Any<Task> b) {
        task_entry_immediately_happens_before(a, b) |=
            task_entry_happens_before(a, b) &&
            !task_entry_sequenced_between(a, b);
      });

      // The logic engine recognizes this rule as a unique cover.
      auto task_entry_uniquely_happens_before = model.def<Task, Task>();
      {
        auto other_successor = model.def<Task, Task>();
        auto other_predecessor = model.def<Task, Task>();
        model.given([&](Any<Task> a, Any<Task> b, Any<Task> c) {
          other_successor(a, b) |=
              task_entry_immediately_happens_before(a, c) &&
              task_entry_unequal(b, c);

          other_predecessor(a, b) |=
              task_entry_immediately_happens_before(c, b) &&
              task_entry_unequal(a, c);
        });

        model.given([&](Any<Task> a, Any<Task> b) {
          task_entry_uniquely_happens_before(a, b) |=
              task_entry_immediately_happens_before(a, b) &&
              !other_successor(a, b) && !other_predecessor(a, b);
        });
      }
      auto task_entry_merge = model.def<Task, Task>();
      {
        auto has_successor = model.def<Task>();
        auto has_multiple_predecessors = model.def<Task>();
        auto weak_merge = model.def<Task, Task>();
        auto has_weak_merge = model.def<Task>();
        auto remaining_successor = model.def<Task, Task>();
        auto has_multiple_remaining_successors = model.def<Task>();

        model.given([&](Any<Task> a, Any<Task> b, Any<Task> c) {
          has_multiple_predecessors(b) |=
              task_entry_immediately_happens_before(a, b) &&
              task_entry_immediately_happens_before(c, b) &&
              task_entry_program_order(a, c);
          has_multiple_remaining_successors(a) |=
              remaining_successor(a, b) && remaining_successor(a, c) &&
              task_entry_program_order(b, c);
        });

        model.given([&](Any<Task> a, Any<Task> b) {
          has_successor(a) |= task_entry_immediately_happens_before(a, b);
          weak_merge(a, b) |= task_entry_immediately_happens_before(a, b) &&
                              weak_task(b) && !has_multiple_predecessors(b) &&
                              !has_successor(b);
          has_weak_merge(a) |= weak_merge(a, b);
          remaining_successor(a, b) |=
              has_weak_merge(a) && task_entry_immediately_happens_before(a, b) &&
              !weak_merge(a, b);

          task_entry_merge(a, b) |= task_entry_uniquely_happens_before(a, b);
          task_entry_merge(a, b) |= weak_merge(a, b);
          task_entry_merge(a, b) |= remaining_successor(a, b) &&
                                    !has_multiple_remaining_successors(a) &&
                                    !has_multiple_predecessors(b);
        });
      }

      auto task_entry_coalescable = model.def<Task>();
      model.given([&](Any<Task> a, Any<Task> b) {
        task_entry_coalescable(b) |= task_entry_merge(a, b);
      });

      model.given([&](Any<Task> t, Any<Operation> op) {
        task(t) |= task_entry(t, op) && !task_entry_coalescable(t);
      });

      auto task_contains_entry = model.def<Task, Task>();
      model.given([&](Any<Task> a, Any<Task> b, Any<Task> c) {
        task_contains_entry(a, a) |= task(a);
        task_contains_entry(a, c) |=
            task_contains_entry(a, b) && task_entry_merge(b, c);
      });

      model.given([&](Any<Task> a, Any<Task> b, Any<Operation> o) {
        task_contains(a, o) |=
            task_contains_entry(a, b) && task_entry_contains(b, o);
      });

      model.given([&](Any<Task> a, Any<Task> b) {
        task_happens_before(a, b) |=
            task(a) && task(b) && task_entry_happens_before(a, b);
      });

      model.given([&](Any<Task> a, Any<Task> b, Any<Task> c) {
        task_happens_before(a, c) |=
            task_happens_before(a, b) && task_happens_before(b, c);
      });

      auto task_happens_before_indirect = model.def<Task, Task>();
      model.given([&](Any<Task> a, Any<Task> b, Any<Task> c) {
        task_happens_before_indirect(a, c) |=
            task_happens_before(a, b) && task_happens_before(b, c);
      });

      model.given([&](Any<Task> a, Any<Task> b) {
        task_dependency(a, b) |=
            task_happens_before(a, b) && !task_happens_before_indirect(a, b);
      });
    }

    {
      auto task_reads = model.def<Task, MemoryLocation>();
      auto task_writes = model.def<Task, MemoryLocation>();
      model.given([&](Any<Task> task, Any<Operation> op, Any<MemoryLocation> loc) {
        task_reads(task, loc) |= task_contains(task, op) && op_reads(op, loc);
        task_writes(task, loc) |= task_contains(task, op) && op_writes(op, loc);
      });

      // The first task is in the previous submission and the second is in
      // the current one. Paths between them cross the boundary once.
      model.given([&](Any<Task> a, Any<Task> b, Any<MemoryLocation> loc) {
        inter_submit_happens_before(a, b) |=
            task_reads(a, loc) && task_writes(b, loc);
        inter_submit_happens_before(a, b) |=
            task_writes(a, loc) && task_reads(b, loc);
        inter_submit_happens_before(a, b) |=
            task_writes(a, loc) && task_writes(b, loc);
      });

      auto inter_submit_indirect = model.def<Task, Task>();
      model.given([&](Any<Task> a, Any<Task> b, Any<Task> c) {
        inter_submit_indirect(a, b) |=
            task_happens_before(a, c) && inter_submit_happens_before(c, b);
        inter_submit_indirect(a, b) |=
            inter_submit_happens_before(a, c) && task_happens_before(c, b);
      });
      model.given([&](Any<Task> a, Any<Task> b) {
        inter_submit_happens_before(a, b) |= inter_submit_indirect(a, b);
        inter_submit_dependency(a, b) |=
            inter_submit_happens_before(a, b) && !inter_submit_indirect(a, b);
      });
    }
  }

  [[nodiscard]] Operation *emit_op(jit::FnCapture fn) noexcept {
    auto *op = model.let<Operation>(fn);
    emit_oprels(op);
    return op;
  }

  [[nodiscard]] Operation *emit_noop() noexcept {
    auto *op = model.let<Operation>();
    emit_oprels(op);
    return op;
  }

  void reads_memory(Operation *op, MemoryLocation *loc) noexcept {
    op_reads(op, loc) |= true;
  };

  void writes_memory(Operation *op, MemoryLocation *loc) noexcept {
    op_writes(op, loc) |= true;
  }

  void modifies_memory(Operation *op, MemoryLocation *loc) noexcept {
    reads_memory(op, loc);
    writes_memory(op, loc);
  }

  void task_fork(bool weak) noexcept {
    pending_task_entry = model.let<Task>();
    pending_task_entry_weak = weak;
  }

public:
  Model model;

public:
  void emit_oprels(Operation *op) {
    if (prev_op != nullptr) {
      op_next(prev_op, op) |= true;
    }
    if (pending_task_entry != nullptr) {
      task_entry_before(pending_task_entry, op) |= true;
      if (pending_task_entry_weak) {
        weak_task(pending_task_entry) |= true;
      }
      pending_task_entry = nullptr;
    }
    prev_op = op;
  }

  // ### Operation Order
  Relation<Operation, Operation> op_next;
  Operation *prev_op;
  Relation<Operation, Operation> op_program_order;
  Relation<Operation, Operation> op_serializes_with;
  Relation<Operation, Operation> op_happens_before;
  // ### Host-Access
  Relation<Operation, MemoryLocation> op_reads;
  Relation<Operation, MemoryLocation> op_writes;
  size_t memory_index;
  // ### Constant-Data
  Relation<MemoryLocation, Constant> const_initalized;

  // ### Tasks
  Relation<Task, Operation> task_entry_before;
  Relation<Task, Operation> task_entry_after;
  Relation<Task> weak_task;
  Relation<Task> task;
  Relation<Task, Operation> task_contains;
  Relation<Task, Task> task_happens_before;
  Relation<Task, Task> task_dependency;
  Relation<Task, Task> inter_submit_happens_before;
  Relation<Task, Task> inter_submit_dependency;
  Task *pending_task_entry;
  bool pending_task_entry_weak;
};

} // namespace strobe::flowlog::intr
