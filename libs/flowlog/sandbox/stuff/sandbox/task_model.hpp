#pragma once

#include "op_barrier_model.hpp"
#include "op_model.hpp"
#include "strobe/flowlog/meta/model.hpp"
#include "strobe/flowlog/meta/relation.hpp"

struct Task : strobe::flowlog::meta::Entity {
  explicit Task(std::string_view name) noexcept : name(name) {}
  std::string name;
};

class TaskModel {
public:
  explicit TaskModel(strobe::flowlog::meta::Model *model, OpModel &op)
      : task_entry_before(model->def<Task, Operation>()),
        task_entry_after(model->def<Task, Operation>()),
        task(model->def<Task>()), task_contains(model->def<Task, Operation>()),
        task_happens_before(model->def<Task, Task>()),
        task_dependency(model->def<Task, Task>())

  {
    using strobe::flowlog::meta::Any;

    auto task_entry = model->def<Task, Operation>();
    {
      auto task_entry_before_at = model->def<Operation>();
      model->given([&](Any<Task> task, Any<Operation> op) {
        task_entry_before_at(op) |= task_entry_before(task, op);
      });
      model->given([&](Any<Task> task, Any<Operation> a, Any<Operation> b) {
        task_entry(task, a) |= task_entry_before(task, a);
        task_entry(task, b) |= task_entry_after(task, a) && op.next(a, b) &&
                               !task_entry_before_at(b);
      });
    }

    auto task_entry_contains = model->def<Task, Operation>();
    {
      auto task_entry_at = model->def<Operation>();
      model->given([&](Any<Task> task, Any<Operation> op) {
        task_entry_at(op) |= task_entry(task, op);
      });
      auto task_entry_between = model->def<Operation, Operation>();

      model->given([&](Any<Operation> a, Any<Operation> b, Any<Operation> c,
                       Any<Task> task) {
        task_entry_between(a, b) |= op.program_order(a, c) &&
                                    op.program_order(c, b) &&
                                    task_entry(task, c);
      });

      model->given(
          [&](Any<Task> task, Any<Operation> begin, Any<Operation> end) {
            task_entry_contains(task, begin) |= task_entry(task, begin);

            task_entry_contains(task, end) |=
                task_entry(task, begin) && op.program_order(begin, end) &&
                !task_entry_between(begin, end) && !task_entry_at(end);
          });
    }

    auto task_entry_program_order = model->def<Task, Task>();
    model->given(
        [&](Any<Task> a, Any<Task> b, Any<Operation> x, Any<Operation> y) {
          task_entry_program_order(a, b) |=
              task_entry(a, x) && task_entry(b, y) && op.program_order(x, y);
        });

    auto task_entry_unequal = model->def<Task, Task>();
    model->given([&](Any<Task> a, Any<Task> b) {
      task_entry_unequal(a, b) |= task_entry_program_order(a, b);
      task_entry_unequal(a, b) |= task_entry_program_order(b, a);
    });

    auto task_entry_happens_before = model->def<Task, Task>();
    model->given(
        [&](Any<Task> a, Any<Task> b, Any<Operation> x, Any<Operation> y) {
          task_entry_happens_before(a, b) |=
              task_entry_program_order(a, b) && task_entry_contains(a, x) &&
              task_entry_contains(b, y) && op.happens_before(x, y);
        });
    model->given([&](Any<Task> a, Any<Task> b, Any<Task> c) {
      task_entry_happens_before(a, c) |=
          task_entry_happens_before(a, b) && task_entry_happens_before(b, c);
    });

    auto task_entry_sequenced_between = model->def<Task, Task>();

    model->given([&](Any<Task> a, Any<Task> b, Any<Task> c) {
      task_entry_sequenced_between(a, b) |=
          task_entry_happens_before(a, c) && task_entry_happens_before(c, b);
    });

    auto task_entry_immediately_happens_before = model->def<Task, Task>();

    model->given([&](Any<Task> a, Any<Task> b) {
      task_entry_immediately_happens_before(a, b) |=
          task_entry_happens_before(a, b) &&
          !task_entry_sequenced_between(a, b);
    });

    auto task_entry_uniquely_happens_before = model->def<Task, Task>();
    {
      auto other_successor = model->def<Task, Task>();
      auto other_predecessor = model->def<Task, Task>();
      model->given([&](Any<Task> a, Any<Task> b, Any<Task> c) {
        other_successor(a, b) |= task_entry_immediately_happens_before(a, c) &&
                                 task_entry_unequal(b, c);

        other_predecessor(a, b) |=
            task_entry_immediately_happens_before(c, b) &&
            task_entry_unequal(a, c);
      });

      model->given([&](Any<Task> a, Any<Task> b) {
        task_entry_uniquely_happens_before(a, b) |=
            task_entry_immediately_happens_before(a, b) &&
            !other_successor(a, b) && !other_predecessor(a, b);
      });
    }
    auto task_entry_coalescable = model->def<Task>();
    model->given([&](Any<Task> a, Any<Task> b) {
      task_entry_coalescable(b) |= task_entry_uniquely_happens_before(a, b);
    });

    model->given([&](Any<Task> t, Any<Operation> op) {
      task(t) |= task_entry(t, op) && !task_entry_coalescable(t);
    });

    auto task_contains_entry = model->def<Task, Task>();
    model->given([&](Any<Task> a, Any<Task> b, Any<Task> c) {
      task_contains_entry(a, a) |= task(a);
      task_contains_entry(a, c) |=
          task_contains_entry(a, b) && task_entry_uniquely_happens_before(b, c);
    });

    model->given([&](Any<Task> a, Any<Task> b, Any<Operation> o) {
      task_contains(a, o) |=
          task_contains_entry(a, b) && task_entry_contains(b, o);
    });

    model->given([&](Any<Task> a, Any<Task> b) {
      task_happens_before(a, b) |=
          task(a) && task(b) && task_entry_happens_before(a, b);
    });

    model->given([&](Any<Task> a, Any<Task> b, Any<Task> c) {
      task_happens_before(a, c) |=
          task_happens_before(a, b) && task_happens_before(b, c);
    });

    auto task_happens_before_indirect = model->def<Task, Task>();
    model->given([&](Any<Task> a, Any<Task> b, Any<Task> c) {
      task_happens_before_indirect(a, c) |=
          task_happens_before(a, b) && task_happens_before(b, c);
    });

    model->given([&](Any<Task> a, Any<Task> b) {
      task_dependency(a, b) |=
          task_happens_before(a, b) && !task_happens_before_indirect(a, b);
    });
  }

  strobe::flowlog::meta::Relation<Task, Operation> task_entry_before;
  strobe::flowlog::meta::Relation<Task, Operation> task_entry_after;

  strobe::flowlog::meta::Relation<Task> task;
  strobe::flowlog::meta::Relation<Task, Operation> task_contains;
  strobe::flowlog::meta::Relation<Task, Task> task_happens_before;
  strobe::flowlog::meta::Relation<Task, Task> task_dependency;
};
