#pragma once

#include "strobe/flowlog/meta/entity.hpp"
#include "strobe/flowlog/meta/model.hpp"
#include "strobe/flowlog/meta/relation.hpp"
#include <string>
#include <string_view>

struct Operation : strobe::flowlog::meta::Entity {
  explicit Operation(std::string_view name) noexcept : name(name) {}
  std::string name;
};

class OpModel {
public:
  explicit OpModel(strobe::flowlog::meta::Model *model)
      : next(model->def<Operation, Operation>()),
        serializes_with(model->def<Operation, Operation>()),
        program_order(model->def<Operation, Operation>()),
        happens_before(model->def<Operation, Operation>()) {
    using strobe::flowlog::meta::Any;

    /// Define program_order as the transitive closure of next.
    model->given([&](Any<Operation> a, Any<Operation> b, Any<Operation> c) {
      program_order(a, b) |= next(a, b);
      program_order(a, c) |= program_order(a, b) && program_order(b, c);
    });

    // serializes with is symmetric.
    model->given([&](Any<Operation> a, Any<Operation> b) {
      serializes_with(a, b) |= serializes_with(b, a);
    });

    /// a happens-before b, iff. all of the following:
    /// (i)  a is program-ordered before b
    /// (ii) a serializes-with b
    model->given([&](Any<Operation> a, Any<Operation> b) {
      happens_before(a, b) |= program_order(a, b) && serializes_with(a, b);
    });

    model->given([&](Any<Operation> a, Any<Operation> b, Any<Operation> c) {
      happens_before(a, c) |= happens_before(a, b) && happens_before(b, c);
    });
  }

  strobe::flowlog::meta::Relation<Operation, Operation> next;
  strobe::flowlog::meta::Relation<Operation, Operation> serializes_with;

  strobe::flowlog::meta::Relation<Operation, Operation> program_order;
  strobe::flowlog::meta::Relation<Operation, Operation> happens_before;
};
