#pragma once

#include "strobe/flowlog/compiler/ddir.hpp"
#include "strobe/flowlog/compiler/sir.hpp"
#include <cstddef>
#include <span>
#include <unordered_set>
#include <variant>

namespace strobe::flowlog::compiler::detail {

inline void materialize_device_definitions(SIR &sir, const DDIR &ddir,
                                           ast::IntrinsicKind kind,
                                           std::span<const std::byte> value) {
  std::unordered_set<const ast::Instruction *> definitions;
  for (const auto &record : ddir.intrinsics) {
    if (record.intrinsic->kind() == kind) {
      if (const auto *definition = record.host_definition()) {
        definitions.insert(definition);
      }
    }
  }
  if (definitions.empty()) {
    return;
  }

  for (auto &invocation : sir.invocations) {
    const auto *deferred =
        std::get_if<SIR::DeferredDefinition>(&invocation.value);
    if (deferred && definitions.contains(deferred->origin)) {
      invocation.value = SIR::ConstantDefinition{
          ast::Literal{value}, deferred->result, deferred->lazy};
    }
  }
}

} // namespace strobe::flowlog::compiler::detail
