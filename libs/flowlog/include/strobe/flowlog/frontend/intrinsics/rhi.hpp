#pragma once

#include "strobe/flowlog/frontend/frontend.hpp"
#include "strobe/rhi/types/access.hpp"
#include "strobe/rhi/types/pipeline_stage.hpp"
#include <cstdint>

namespace strobe::flowlog::intrinsics {

using buffer = void *;
using cmdbuf = void *;

using queue = void *;
using timepoint = void *;

struct lifetime {
  uint32_t begin;
  uint32_t end;
};

struct barrier_info {
  bool active;
};

buffer decl_buffer() noexcept;
cmdbuf decl_cmdbuf() noexcept;
queue decl_queue() noexcept;
timepoint decl_timepoint() noexcept;

// ordered intrinsics.

void bind_buffer(buffer buffer, frontend::location location) noexcept;

void bind_timepoint(buffer buffer, frontend::location location) noexcept;

void discard_buffer(buffer buffer, frontend::location serial) noexcept;

// returns a location of a Object<lifetime>
frontend::location lifetime_of(buffer buffer) noexcept;

void buffer_access(cmdbuf cmd, buffer buffer, rhi::PipelineStage stage,
                   rhi::Access access) noexcept;

void queue_submit(queue queue, cmdbuf cmd, timepoint timepoint,
                  frontend::location serial) noexcept;
void queue_wait(queue queue, timepoint timepoint) noexcept;

timepoint queue_timeline(queue queue);

void fence_wait(timepoint timepoint, frontend::location serial) noexcept;

frontend::location barrier_at(cmdbuf cmd);

} // namespace strobe::flowlog::intrinsics
