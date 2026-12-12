#pragma once

#include "strobe/core/containers/vector.hpp"
#include "strobe/core/graph/node_id.hpp"
#include "strobe/flowlog/compiler/ddir.hpp"
#include "strobe/flowlog/compiler/lir.hpp"

namespace strobe::flowlog::compiler {

struct CDIR {
  struct HostOperation {
    NodeId task;
    const LIR::Operation *operation; // Borrowed from TIR.
  };

  struct FenceWait {
    HostOperation wait;
    // The device completion must precede the return from the host wait.
    DDIR::IntrinsicId origin;
  };

  // Captured queue submit calls, indexed by DDIR::SubmissionId.
  Vector<HostOperation> submits;
  Vector<FenceWait> fence_waits;
  // Buffer, descriptor, and timepoint bindings in recording order.
  Vector<DDIR::IntrinsicId> bindings;
};

} // namespace strobe::flowlog::compiler
