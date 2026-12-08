#pragma once

#include "op_model.hpp"
class OpBarrierModel {
public:
  explicit OpBarrierModel(strobe::flowlog::meta::Model *model, OpModel &op)
      : barrier_before(model->def<Operation>()),
        barrier_after(model->def<Operation>()) {
    using strobe::flowlog::meta::Any;

    auto barrier = model->def<Operation>();
    model->given([&](Any<Operation> a, Any<Operation> b) {
      barrier(a) |= barrier_before(a);
      barrier(b) |= barrier_after(a) && op.next(a, b);
    });

    model->given([&](Any<Operation> a, Any<Operation> b, Any<Operation> c) {
      op.serializes_with(a, c) |=
          barrier(b) && op.program_order(a, b) && op.program_order(b, c);
    });
  }

  strobe::flowlog::meta::Relation<Operation> barrier_before;
  strobe::flowlog::meta::Relation<Operation> barrier_after;
};
