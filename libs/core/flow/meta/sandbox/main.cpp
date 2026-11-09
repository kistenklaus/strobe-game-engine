
#include "strobe/core/flow/meta/entity.hpp"
#include "strobe/core/flow/meta/instance.hpp"
#include "strobe/core/flow/meta/memory_model.hpp"
#include "strobe/core/flow/meta/relation.hpp"
#include "strobe/core/flow/meta/rule.hpp"

using namespace strobe;

int main() {

  flow::meta::MemoryModel memoryModel{};

  flow::meta::Entity operation = memoryModel.let();
  flow::meta::Entity location = memoryModel.let();
  flow::meta::Entity access = memoryModel.let();

  flow::meta::Relation program_order = memoryModel.let(operation, operation);
  flow::meta::Relation happens_before = memoryModel.let(operation, operation);

  memoryModel.given([&](flow::meta::Instance lhs, flow::meta::Instance rhs) {
    (program_order(lhs, rhs)).implies(happens_before(lhs, rhs));
  });

  memoryModel.given([&](flow::meta::Instance a, flow::meta::Instance b,
                        flow::meta::Instance c) {
    (program_order(a, b) && program_order(b, c)).implies(program_order(a, c));
  });

  // memoryModel.when(program_order(operation, operation));

  // flow::meta::EntityType operation = memoryModel.declEntityType();
  // flow::meta::EntityType location = memoryModel.declEntityType();
  // flow::meta::EntityType agent = memoryModel.declEntityType();
  // flow::meta::EntityType access = memoryModel.declEntityType();
  //
  // flow::meta::Relation program_order =
  //     memoryModel.declRelation(operation, operation);
  //
  // flow::meta::Relation happens_before =
  //     memoryModel.declRelation(operation, operation);
  //
  // auto a = memoryModel.let(operation);
  // auto b = memoryModel.let(operation);
  //
  //
  // memoryModel
  //     .when([&](flow::meta::Entity a, flow::meta::Entity b) -> bool {
  //       return program_order(a, b);
  //     })
  //     .then([&](flow::meta::Entity a, flow::meta::Entity b) {
  //       return happens_before(a, b);
  //     });
}
