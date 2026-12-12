#pragma once

#include "strobe/flowlog/frontend/intrinsics/enums.hpp"
#include <cstdint>

namespace strobe::flowlog::intrinsics {

struct lifetime {
  std::uint32_t begin;
  std::uint32_t end;
};

struct barrier_info {
  bool active;
  PipelineStage src_stage;
  Access src_access;
  PipelineStage dst_stage;
  Access dst_access;
};

} // namespace strobe::flowlog::intrinsics
