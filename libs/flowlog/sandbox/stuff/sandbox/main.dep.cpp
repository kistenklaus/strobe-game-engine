#include "access_model.hpp"
#include "op_model.hpp"
#include "strobe/flowlog/meta/any.hpp"
#include "strobe/flowlog/meta/entity.hpp"
#include "strobe/flowlog/meta/model.hpp"
#include <chrono>
#include <fmt/format.h>

using namespace strobe;

struct Task : flowlog::meta::Entity {
  explicit Task(std::string_view name) noexcept : name(name) {}
  std::string name;
};

struct CommandBuffer : flowlog::meta::Entity {
  explicit CommandBuffer(std::string_view name) noexcept : name(name) {}
  std::string name;
};

int main() {
  flowlog::meta::Model model;

  OpModel op{&model};
  AccessModel access{&model, op};

  // later in lang.
  Operation *prev_op = nullptr;
  auto emit_op = [&](std::string_view opName) -> Operation * {
    auto operation = model.let<Operation>(opName);
    if (prev_op != nullptr) {
      op.next(prev_op, operation) |= true;
    }
    prev_op = operation;
    return operation;
  };

  auto foo = emit_op("foo");
  auto bar = emit_op("bar");

  op.serializes_with(foo, bar) |= true;
  // op.happens_before(foo,bar) |= true;

  fmt::println("{}", *op.happens_before(foo, bar));

  model.given([&](flowlog::meta::Any<Operation> a, flowlog::meta::Any<Operation> b) {
    // for (const auto &m : *op.program_order(a, b)) {
    //   fmt::println("{} program-ordered-before {}", m[a]->name, m[b]->name);
    // }
    // for (const auto &m : *op.happens_before(a, b)) {
    //   fmt::println("{} happens-before {}", m[a]->name, m[b]->name);
    // }
  });

  // auto emit_task_barrier = [&](std::string_view taskName) {
  //   pending_task_barrier = model.let<Task>(taskName);
  // };

  // auto read = model.let<Access>("read");
  // auto write = model.let<Access>("write");
  //
  // ### Host-Task scheduling:
  
  // inserted by program
  auto next = model.def<Operation, Operation>();
  auto accesses = model.def<Operation, Access, MemoryLocation>();
  auto task_entry_before = model.def<Task, Operation>();
  auto task_entry_after = model.def<Task, Operation>();
  
  auto program_order = model.def<Operation, Operation>();
  auto preversed_program_order = model.def<Operation, Operation>();
  
  auto task_entry = model.def<Task, Operation>();
  auto task_entry_at = model.def<Operation>();
  auto task_entry_before_at = model.def<Operation>();
  auto task_entry_between = model.def<Operation, Operation>();

  auto task_entry_contains = model.def<Task, Operation>();
  auto task_entry_accesses = model.def<Task, Access, MemoryLocation>();
  
  auto task_entry_program_order = model.def<Task, Task>();
  auto task_entry_sequenced_before = model.def<Task, Task>();
  
  auto task_entry_sequenced_between = model.def<Task, Task>();
  auto task_entry_immediately_sequenced_before = model.def<Task, Task>();
  auto task_entry_unequal = model.def<Task, Task>();
  auto task_entry_uniquely_sequenced_before = model.def<Task, Task>();
  auto task_entry_coalescable = model.def<Task>();
  auto task = model.def<Task>();
  auto task_contains_entry = model.def<Task, Task>();
  auto task_contains = model.def<Task, Operation>();
  auto task_immediately_sequenced_before = model.def<Task, Task>();
  auto task_dependency = task_immediately_sequenced_before;
  
  model.given([&](flowlog::meta::Any<Operation> a, flowlog::meta::Any<Operation> b) {
    program_order(a, b) |= next(a, b);
  });
  
  model.given([&](flowlog::meta::Any<Operation> a, flowlog::meta::Any<Operation> b,
                  flowlog::meta::Any<Operation> c) {
    program_order(a, c) |= next(a, b) && program_order(b, c);
  });
  
  model.given([&](flowlog::meta::Any<Task> task, flowlog::meta::Any<Operation> op) {
    task_entry_before_at(op) |= task_entry_before(task, op);
  });
  
  model.given([&](flowlog::meta::Any<Task> task, flowlog::meta::Any<Operation> a,
                  flowlog::meta::Any<Operation> b) {
    task_entry(task, a) |= task_entry_before(task, a);
    task_entry(task, b) |=
        task_entry_after(task, a) && next(a, b) && !task_entry_before_at(b);
  });
  
  model.given([&](flowlog::meta::Any<Task> task, flowlog::meta::Any<Operation> op) {
    task_entry_at(op) |= task_entry(task, op);
  });
  
  model.given([&](flowlog::meta::Any<Operation> a, flowlog::meta::Any<Operation> b,
                  flowlog::meta::Any<Operation> c, flowlog::meta::Any<Task> task) {
    task_entry_between(a, b) |=
        program_order(a, c) && program_order(c, b) && task_entry(task, c);
  });
  model.given([&](flowlog::meta::Any<Task> task, flowlog::meta::Any<Operation> begin,
                  flowlog::meta::Any<Operation> op) {
    task_entry_contains(task, begin) |= task_entry(task, begin);
  
    task_entry_contains(task, op) |=
        task_entry(task, begin) && program_order(begin, op) &&
        !task_entry_between(begin, op) && !task_entry_at(op);
  });
  
  // TODO: Check me again with a fixed solver implementation.
  // model.given([&](flowlog::meta::Any<Task> task, flowlog::meta::Any<Operation> op) {
  //   task_entry_contains(task, op) |= task_entry(task, op);
  // });
  //
  // model.given([&](flowlog::meta::Any<Task> task, flowlog::meta::Any<Operation> a,
  //                 flowlog::meta::Any<Operation> b) {
  //   task_entry_contains(task, b) |=
  //       task_entry_contains(task, a) && next(a, b) && !task_entry_at(b);
  // });
  
  model.given([&](flowlog::meta::Any<Task> task, flowlog::meta::Any<MemoryLocation> loc,
                  flowlog::meta::Any<Access> access, flowlog::meta::Any<Operation> op) {
    task_entry_accesses(task, access, loc) |=
        task_entry_contains(task, op) && accesses(op, access, loc);
  });
  
  model.given([&](flowlog::meta::Any<Task> a, flowlog::meta::Any<Task> b,
                  flowlog::meta::Any<Operation> entryA,
                  flowlog::meta::Any<Operation> entryB) {
    task_entry_program_order(a, b) |= //
        task_entry(a, entryA) && task_entry(b, entryB) &&
        program_order(entryA, entryB);
  });
  
  model.given(
      [&](flowlog::meta::Any<Task> a, flowlog::meta::Any<Task> b, flowlog::meta::Any<Task> c) {
        task_entry_program_order(a, c) |=
            task_entry_program_order(a, b) && task_entry_program_order(b, c);
      });
  
  // auto op_hazard = model.def<Operation, Operation>();
  
  
  model.given([&](flowlog::meta::Any<Task> a, flowlog::meta::Any<Task> b,
                  flowlog::meta::Any<MemoryLocation> loc) {
    task_entry_sequenced_before(a, b) |=
        task_entry_program_order(a, b) && (task_entry_accesses(a, read, loc)
        &&
                                           task_entry_accesses(b, write,
                                           loc));
  
    task_entry_sequenced_before(a, b) |=
        task_entry_program_order(a, b) && (task_entry_accesses(a, write, loc)
        &&
                                           task_entry_accesses(b, write,
                                           loc));
  
    task_entry_sequenced_before(a, b) |=
        task_entry_program_order(a, b) && (task_entry_accesses(a, write, loc)
        &&
                                           task_entry_accesses(b, read,
                                           loc));
  });
  
  model.given([&](flowlog::meta::Any<Task> a, flowlog::meta::Any<Task> b,
                  flowlog::meta::Any<Task> c) {
    task_entry_sequenced_before(a, c) |=
        task_entry_sequenced_before(a, b) && task_entry_sequenced_before(b,
        c);
  });
  
  model.given([&](flowlog::meta::Any<Task> a, flowlog::meta::Any<Task> b,
                  flowlog::meta::Any<Task> c) {
    task_entry_sequenced_between(a, b) |=
        task_entry_sequenced_before(a, c) && task_entry_sequenced_before(c,
        b);
  });
  
  model.given([&](flowlog::meta::Any<Task> a, flowlog::meta::Any<Task> b) {
    task_entry_immediately_sequenced_before(a, b) |=
        task_entry_sequenced_before(a, b) &&
        !task_entry_sequenced_between(a, b);
  });
  
  model.given([&](flowlog::meta::Any<Task> a, flowlog::meta::Any<Task> b) {
    task_entry_unequal(a, b) |= task_entry_program_order(a, b);
    task_entry_unequal(a, b) |= task_entry_program_order(b, a);
  });
  
  // TODO: check me again with a fixed logic solver.
  // {
  //   auto multiple_successors = model.def<Task>();
  //   auto multiple_predecessors = model.def<Task>();
  //
  //   model.given([&](flowlog::meta::Any<Task> a, flowlog::meta::Any<Task> b,
  //                   flowlog::meta::Any<Task> c) {
  //     multiple_successors(a) |= task_entry_immediately_sequenced_before(a,
  b)
  //     &&
  //                               task_entry_immediately_sequenced_before(a,
  c)
  //                               && task_entry_unequal(b, c);
  //
  //     multiple_predecessors(b) |=
  //         task_entry_immediately_sequenced_before(a, b) &&
  //         task_entry_immediately_sequenced_before(c, b) &&
  //         task_entry_unequal(a, c);
  //   });
  //
  //   model.given([&](flowlog::meta::Any<Task> a, flowlog::meta::Any<Task> b) {
  //     task_entry_uniquely_sequenced_before(a, b) |=
  //         task_entry_immediately_sequenced_before(a, b) &&
  //         !multiple_successors(a) && !multiple_predecessors(b);
  //   });
  // }
  {
    auto other_successor = model.def<Task, Task>();
    auto other_predecessor = model.def<Task, Task>();
    model.given([&](flowlog::meta::Any<Task> a, flowlog::meta::Any<Task> b,
                    flowlog::meta::Any<Task> c) {
      other_successor(a, b) |= task_entry_immediately_sequenced_before(a, c)
      &&
                               task_entry_unequal(b, c);
  
      other_predecessor(a, b) |=
          task_entry_immediately_sequenced_before(c, b) &&
          task_entry_unequal(a, c);
    });
  
    model.given([&](flowlog::meta::Any<Task> a, flowlog::meta::Any<Task> b) {
      task_entry_uniquely_sequenced_before(a, b) |=
          task_entry_immediately_sequenced_before(a, b) &&
          !other_successor(a, b) && !other_predecessor(a, b);
    });
  }
  model.given([&](flowlog::meta::Any<Task> a, flowlog::meta::Any<Task> b) {
    task_entry_coalescable(b) |= task_entry_uniquely_sequenced_before(a, b);
  });
  
  model.given([&](flowlog::meta::Any<Task> t, flowlog::meta::Any<Operation> op) {
    task(t) |= task_entry(t, op) && !task_entry_coalescable(t);
  });
  
  model.given([&](flowlog::meta::Any<Task> t) {
    task_contains_entry(t, t) |= task(t); //
  });

  model.given([&](flowlog::meta::Any<Task> task, flowlog::meta::Any<Task> entry,
                  flowlog::meta::Any<Task> next) {
    task_contains_entry(task, next) |=
        task_contains_entry(task, entry) &&
        task_entry_uniquely_sequenced_before(entry, next);
  });

  model.given([&](flowlog::meta::Any<Task> task, flowlog::meta::Any<Task> entry,
                  flowlog::meta::Any<Operation> op) {
    task_contains(task, op) |=
        task_contains_entry(task, entry) && task_entry_contains(entry, op);
  });
  
  model.given([&](flowlog::meta::Any<Task> a, flowlog::meta::Any<Task> b,
                  flowlog::meta::Any<Task> entryA, flowlog::meta::Any<Task> entryB) {
    // alias: task_dependency(a,b) |=
    task_immediately_sequenced_before(a, b) |=
        task_contains_entry(a, entryA) &&
        task_entry_immediately_sequenced_before(entryA, entryB) &&
        task_contains_entry(b, entryB) && !task_contains_entry(a, entryB);
  });
  
  // // #### Device ordering
  // auto records_cmd = model.def<Operation, CommandBuffer>();
  // auto recorded_before = model.def<Operation, Operation>();
  //
  // model.given([&](flowlog::meta::Any<Operation> a, flowlog::meta::Any<Operation> b,
  //                 flowlog::meta::Any<CommandBuffer> cmd) {
  //   recorded_before(a, b) |=
  //       records_cmd(a, cmd) && records_cmd(b, cmd) && program_order(a, b);
  // });
  //
  // // later in lang.
  // Operation *prev_op = nullptr;
  // Task *pending_task_barrier = nullptr;
  // auto emit_op = [&](std::string_view opName, MemoryLocation *loc,
  //                    Access *access, CommandBuffer *cmd = nullptr) {
  //   auto op = model.let<Operation>(opName);
  //   if (prev_op != nullptr) {
  //     next(prev_op, op) |= true;
  //   }
  //
  //   accesses(op, access, loc) |= true;
  //
  //   if (cmd != nullptr) {
  //     records_cmd(cmd, op) |= true;
  //   }
  //
  //   if (pending_task_barrier) {
  //     task_entry_before(pending_task_barrier, op) |= true;
  //     pending_task_barrier = nullptr;
  //   }
  //   prev_op = op;
  // };
  //
  // auto emit_task_barrier = [&](std::string_view taskName) {
  //   pending_task_barrier = model.let<Task>(taskName);
  // };
  //
  // auto x = model.let<MemoryLocation>("x");
  // auto y = model.let<MemoryLocation>("y");
  // auto cmd = model.let<CommandBuffer>("cmd");
  //
  // emit_task_barrier("task1");
  // emit_op("foo", x, write);
  // emit_op("baz", y, read, cmd);
  //
  // emit_task_barrier("task2");
  // emit_op("foo2", x, read);
  // emit_op("bar2", y, read);
  //
  // emit_task_barrier("task3");
  // emit_op("baz", y, read, cmd);
  //
  // // Operation *prev = nullptr;
  // // for (uint32_t i = 0; i < 1; ++i) {
  // //   auto foo = model.let<Operation>("foo");
  // //   if (prev != nullptr) {
  // //     next(prev, foo) |= true;
  // //   }
  // //   accesses(foo, write, x) |= true;
  // //   task_entry_before(model.let<Task>("task1"), foo) |= true;
  // //   auto bar = model.let<Operation>("bar");
  // //   next(foo, bar) |= true;
  // //   accesses(bar, read, x) |= true;
  // //   task_entry_after(model.let<Task>("task2"), bar) |= true;
  // //
  // //   auto zar = model.let<Operation>("zar");
  // //   next(bar, zar) |= true;
  // //   accesses(zar, write, x) |= true;
  // //   task_entry_before(model.let<Task>("task3"), zar) |= true;
  // //   auto baz = model.let<Operation>("baz");
  // //   next(zar, baz) |= true;
  // //   accesses(baz, read, x) |= true;
  // //   task_entry_after(model.let<Task>("task4"), baz) |= true;
  // //   prev = baz;
  // // }
  //
  // auto start = std::chrono::high_resolution_clock::now();
  //
  // model.given([&](flowlog::meta::Any<Task> task1, flowlog::meta::Any<Task> task2,
  //                 flowlog::meta::Any<Operation> op, flowlog::meta::Any<MemoryLocation>
  //                 loc, flowlog::meta::Any<Access> access) {
  //   for (const auto &m : *task_entry_contains(task1, op)) {
  //     // fmt::println("{} entry contains {}", m[task1]->name, m[op]->name);
  //   }
  //   for (const auto &m : *task_entry_accesses(task1, access, loc)) {
  //     // fmt::println("{} {} {}", m[task1]->name, m[access]->name,
  //     // m[loc]->name);
  //   }
  //
  //   for (const auto &m : *task_entry_uniquely_sequenced_before(task1, task2))
  //   {
  //     // fmt::println("{} linearly succeeds {}", m[task1]->name,
  //     // m[task2]->name);
  //   }
  //
  //   for (const auto &m : *task(task1)) {
  //     // fmt::println("uncoalesced task: {:?}", m[task1]->name);
  //   }
  //
  //   fmt::println("");
  //
  //   for (const auto &m : *task_contains(task1, op)) {
  //     fmt::println("{} contains {}", m[task1]->name, m[op]->name);
  //   }
  //   fmt::println("");
  //
  //   for (const auto &m : *task_dependency(task1, task2)) {
  //     fmt::println("{} depends on {}", m[task1]->name, m[task2]->name);
  //   }
  //   fmt::println("");
  // });
  //
  // auto end = std::chrono::high_resolution_clock::now();
  //
  // fmt::println(
  //     "took: {}ms",
  //     std::chrono::duration_cast<std::chrono::duration<float, std::milli>>(
  //         end - start)
  //         .count());
  //
  // fmt::println("cache-usage: {}", model.cacheUsage());
}
