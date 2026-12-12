#pragma once

#include "strobe/core/containers/span.hpp"
#include "strobe/core/containers/vector.hpp"
#include "strobe/flowlog/compiler/ast/reference.hpp"
#include "strobe/jit/jit.hpp"
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace strobe::flowlog::ast {

enum class DeferredPhase {
  InitEligible,
  AtRecordingSite,
};

class Instruction {
public:
  Instruction(uint32_t index, std::optional<jit::FnCapture> fn,
              Vector<Reference> arguments, std::string_view dname = {})
      : m_index(index), m_dname(dname), m_fn(fn),
        m_arguments(std::move(arguments)) {}

  Instruction(uint32_t index, Location &deferred_result, DeferredPhase phase)
      : m_index(index), m_deferred_phase(phase) {
    m_arguments.emplace_back(&deferred_result, Access::Constructs);
  }

  uint32_t index() const noexcept { return m_index; }
  std::string_view dname() const noexcept { return m_dname; }
  const std::optional<jit::FnCapture> &fn() const noexcept { return m_fn; }
  span<const Reference> arguments() const noexcept { return m_arguments; }
  std::optional<DeferredPhase> deferred_phase() const noexcept {
    return m_deferred_phase;
  }

private:
  uint32_t m_index;
  std::string m_dname;
  std::optional<jit::FnCapture> m_fn;
  Vector<Reference> m_arguments;
  std::optional<DeferredPhase> m_deferred_phase;
};

} // namespace strobe::flowlog::ast
