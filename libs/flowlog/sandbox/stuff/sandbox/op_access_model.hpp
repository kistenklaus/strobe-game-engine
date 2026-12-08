#pragma once
#include "op_model.hpp"
#include "strobe/flowlog/meta/entity.hpp"
#include "strobe/flowlog/meta/relation.hpp"
#include <string>
#include <string_view>

struct MemoryLocation : strobe::flowlog::meta::Entity {
  explicit MemoryLocation(std::string_view name) noexcept : name(name) {}
  std::string name;
};

class OpAccessModel {
public:
  explicit OpAccessModel(strobe::flowlog::meta::Model *model, OpModel &op)
      : reads(model->def<Operation, MemoryLocation>()),
        writes(model->def<Operation, MemoryLocation>()),
        modifies(model->def<Operation, MemoryLocation>()) {
    using strobe::flowlog::meta::Any;

    model->given([&](Any<Operation> a, Any<MemoryLocation> loc) {
      reads(a, loc) |= modifies(a, loc);
      writes(a, loc) |= modifies(a, loc);
    });

    /// Operations a and b serialize iff. given a memory location loc, one of
    /// the following is true:
    ///   (i) a is a read of loc and b is a write of loc (RAW)
    ///  (ii) a is a write of loc and b is a read of loc (WAR)
    /// (iii) a is a write of loc and b is a write of loc (WAR)
    model->given(
        [&](Any<Operation> a, Any<Operation> b, Any<MemoryLocation> loc) {
          op.serializes_with(a, b) |= reads(a, loc) && writes(b, loc);
          op.serializes_with(a, b) |= writes(a, loc) && reads(b, loc);
          op.serializes_with(a, b) |= writes(a, loc) && writes(b, loc);
        });
  }
  strobe::flowlog::meta::Relation<Operation, MemoryLocation> reads;
  strobe::flowlog::meta::Relation<Operation, MemoryLocation> writes;
  strobe::flowlog::meta::Relation<Operation, MemoryLocation> modifies;
};
