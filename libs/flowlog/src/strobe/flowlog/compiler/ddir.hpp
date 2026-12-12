#pragma once

#include "strobe/core/containers/vector.hpp"
#include "strobe/core/graph/graph.hpp"
#include "strobe/flowlog/compiler/oir.hpp"
#include <cstdint>
#include <variant>

namespace strobe::flowlog::compiler {

struct DDIR {
  using IntrinsicId = std::uint32_t;
  using SubmissionId = std::uint32_t;

  struct RecordedIntrinsic {
    const ast::Intrinsic *intrinsic;
    std::uint32_t segment;
    std::uint32_t operation;
    const OIR::Operation *source;
    const OIR::Operation *next = nullptr; // Next operation in the same body.
    bool in_control_flow = false;

    // Available for result intrinsics after host dependency analysis.
    const ast::Instruction *host_definition() const noexcept {
      const auto *result = intrinsic->host_result();
      return result ? result->constructor() : nullptr;
    }
  };

  struct Submission {
    ast::Intrinsic::QueueSubmit info;
    NodeId begin;
    NodeId completion;
  };

  enum class EventKind {
    SubmissionBegin,
    BufferAccess,
    Barrier,
    Branch,
    Loop,
    Join,
    SubmissionComplete,
  };

  struct Event {
    EventKind kind;
    std::variant<IntrinsicId, const OIR::Operation *> origin;
    SubmissionId submission;
  };

  // These edges describe command and submission order. Memory visibility is
  // expressed separately by the memory dependencies.
  enum class OrderKind {
    CommandOrder,
    QueueOrder,
    Then,
    Else,
    LoopBody,
    LoopSkip,
  };

  struct MemoryDependency {
    NodeId source;
    NodeId target;
    const ast::DeviceObject *buffer;
  };

  // Recording order, with pointers borrowed from the DSL and OIR. The segment
  // and operation indices identify the enclosing outer operation.
  Vector<RecordedIntrinsic> intrinsics;
  Vector<Submission> submissions;
  Graph<Event, OrderKind> order;
  // Loop bodies contribute their boundary effects.
  Vector<MemoryDependency> memory_dependencies;
  Vector<MemoryDependency> inter_submit_dependencies;
  Vector<ast::Intrinsic::DiscardBuffer> boundary_discards;
};

} // namespace strobe::flowlog::compiler
