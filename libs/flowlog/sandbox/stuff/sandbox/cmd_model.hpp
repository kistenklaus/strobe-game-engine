#pragma once

#include "op_model.hpp"
#include "strobe/flowlog/meta/entity.hpp"
#include "strobe/flowlog/meta/model.hpp"

struct CommandPool : strobe::flowlog::meta::Entity {
  explicit CommandPool(std::string_view name) noexcept : name(name) {}
  std::string name;
};

struct CommandBuffer : strobe::flowlog::meta::Entity {
  explicit CommandBuffer(std::string_view name) noexcept : name(name) {}
  std::string name;
};

struct Timepoint : strobe::flowlog::meta::Entity {
  explicit Timepoint(std::string_view name) noexcept : name(name) {}
  std::string name;
};

struct Queue : strobe::flowlog::meta::Entity {
  explicit Queue(std::string_view name) noexcept : name(name) {}
  std::string name;
};

class CmdModel {
public:
  explicit CmdModel(strobe::flowlog::meta::Model *model, OpModel &op)
      :

        allocs(model->def<Operation, CommandPool, CommandBuffer>()),
        records(model->def<Operation, CommandBuffer>()),
        submits(model->def<Operation, Queue, CommandBuffer>()),
        present(model->def<Operation, Queue>()),
        happens_before(model->def<Operation, Operation>()),
        signals(model->def<Operation, Queue, Timepoint>()),
        waits(model->def<Operation, Queue, Timepoint>()),
        signaled_at(model->def<Timepoint, Operation>()),
        host_waits(model->def<Operation, Timepoint>()),
        submitted_before(model->def<CommandBuffer, CommandBuffer>()),
        inter_queue_happens_before(model->def<CommandBuffer, CommandBuffer>()) {
    using strobe::flowlog::meta::Any;

    auto allocated_from = model->def<CommandPool, CommandBuffer>();
    model->given(
        [&](Any<CommandPool> pool, Any<CommandBuffer> cmd, Any<Operation> a) {
          allocated_from(pool, cmd) |= allocs(a, pool, cmd);
        });

    /// host side synchronization:
    {
      // Rule: Two recording operations serialize if they record onto
      // command buffers allocated from the same pool.
      model->given([&](Any<Operation> a, Any<Operation> b,
                       Any<CommandBuffer> cmd0, Any<CommandBuffer> cmd1,
                       Any<CommandPool> pool) {
        op.serializes_with(a, b) |= records(a, cmd0) && records(b, cmd1) &&
                                    allocated_from(pool, cmd0) &&
                                    allocated_from(pool, cmd1);
      });

      model->given([&](Any<Operation> a, Any<Operation> b, Any<Timepoint> t) {
        op.serializes_with(a, b) |= host_waits(a, t) && op.program_order(a, b);
      });
    }

    {
      model->given([&](Any<Timepoint> t, Any<Operation> a, Any<Operation> b) {
        signaled_at(t, a) |= host_waits(b, t) && op.happens_before(b, a);
      });
    }

    {
      // Command buffer submission order (defined per queue!)
      model->given([&](Any<CommandBuffer> cmd0, Any<CommandBuffer> cmd1,
                       Any<Queue> queue, Any<Operation> a, Any<Operation> b) {
        submitted_before(cmd0, cmd1) |= submits(a, queue, cmd0) &&
                                        submits(b, queue, cmd1) &&
                                        op.happens_before(a, b);
      });
      model->given([&](Any<CommandBuffer> a, Any<CommandBuffer> b,
                       Any<CommandBuffer> c) {
        submitted_before(a, c) |=
            submitted_before(a, b) && submitted_before(b, c);
      });
    }

    {
      model->given([&](Any<CommandBuffer> cmd0, Any<CommandBuffer> cmd1) {
        inter_queue_happens_before(cmd0, cmd1) |= submitted_before(cmd0, cmd1);
      });

      model->given([&](Any<CommandBuffer> cmd0, Any<CommandBuffer> cmd1,
                       Any<Queue> queue0, Any<Queue> queue1, Any<Operation> s0,
                       Any<Operation> s1, Any<Operation> w, Any<Operation> t) {
        inter_queue_happens_before(cmd0, cmd1) |=
            submits(s0, queue0, cmd0) && signals(s0, queue0, t) &&
            waits(w, queue1, t) && submits(s1, queue1, cmd1) &&
            op.happens_before(w, s1);
      });

      model->given([&](Any<CommandBuffer> cmd0, Any<CommandBuffer> cmd1,
                       Any<Operation> a, Any<Operation> b, Any<Queue> queue0,
                       Any<Queue> queue1, Any<Timepoint> t) {
        inter_queue_happens_before(cmd0, cmd1) |=                //
            signals(a, queue0, t) && submits(a, queue0, cmd0) && //
            submits(b, queue1, cmd1) &&                          //
            signaled_at(t, b);
      });

      model->given([&](Any<CommandBuffer> a, Any<CommandBuffer> b,
                       Any<CommandBuffer> c) {
        inter_queue_happens_before(a, c) |= inter_queue_happens_before(a, b) &&
                                            inter_queue_happens_before(b, c);
      });
    }

    {
      // Definition: program_order:
      // Two operations a and b are cmd program-ordered if
      // (i)  both record onto the same command buffer and a happens before b.
      // (ii) both are recorded to different command buffers, where a's command
      //      buffers is submitted (happens-before) b's command buffers
      //      submission on the same queue.
      model->given(
          [&](Any<Operation> a, Any<Operation> b, Any<CommandBuffer> cmd) {
            happens_before(a, b) |=
                records(a, cmd) && records(b, cmd) && op.happens_before(a, b);
          });
      model->given([&](Any<Operation> a, Any<Operation> b,
                       Any<CommandBuffer> cmd0, Any<CommandBuffer> cmd1) {
        happens_before(a, b) |= records(a, cmd0) && records(b, cmd1) &&
                                inter_queue_happens_before(cmd0, cmd1);
      });

      auto records_something = model->def<Operation>();
      model->given([&](Any<Operation> a, Any<CommandBuffer> cmd) {
        records_something(a) |= records(a, cmd);
      });

      // NOTE: really really double check me!
      model->given([&](Any<Operation> a, Any<Operation> b, Any<Operation> c,
                       Any<Queue> queue, Any<CommandBuffer> cmd) {
        happens_before(a, b) |= !records_something(a) && records(b, cmd) &&
                                submits(c, queue, cmd) &&
                                op.happens_before(a, c) &&
                                op.happens_before(b, c);

        happens_before(a, b) |= !records_something(a) &&
                                !records_something(b) &&
                                op.happens_before(a, b);
      });

      model->given([&](Any<Operation> a, Any<Operation> b, Any<Operation> c) {
        happens_before(a, c) |= happens_before(a, b) && happens_before(b, c);
      });
    }
  }
  strobe::flowlog::meta::Relation<Operation, CommandPool, CommandBuffer> allocs;

  strobe::flowlog::meta::Relation<Operation, CommandBuffer> records;
  strobe::flowlog::meta::Relation<Operation, Queue, CommandBuffer> submits;
  strobe::flowlog::meta::Relation<Operation, Queue> present;

  strobe::flowlog::meta::Relation<Operation, Operation> happens_before;

  strobe::flowlog::meta::Relation<Operation, Queue, Timepoint> signals;
  strobe::flowlog::meta::Relation<Operation, Queue, Timepoint> waits;

  strobe::flowlog::meta::Relation<Timepoint, Operation> signaled_at;

  strobe::flowlog::meta::Relation<Operation, Timepoint> host_waits;

  strobe::flowlog::meta::Relation<CommandBuffer, CommandBuffer> submitted_before;

  strobe::flowlog::meta::Relation<CommandBuffer, CommandBuffer>
      inter_queue_happens_before;
};
