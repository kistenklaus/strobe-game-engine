#pragma once

#include "strobe/flowlog/compiler/materialize_device_definitions.hpp"
#include "strobe/flowlog/frontend/intrinsics/structs.hpp"
#include <span>

namespace strobe::flowlog::compiler {

inline void barrier_placement(SIR &sir, const DDIR &ddir) {
  ZoneScopedN("flowlog::barrier_placement");
  constexpr auto all_access = static_cast<intrinsics::Access>(
      intrinsics::memory_read | intrinsics::memory_write);
  constexpr intrinsics::barrier_info barrier{
      .active = true,
      .src_stage = intrinsics::all_commands,
      .src_access = all_access,
      .dst_stage = intrinsics::all_commands,
      .dst_access = all_access,
  };
  detail::materialize_device_definitions(
      sir, ddir, ast::IntrinsicKind::BarrierAt,
      std::as_bytes(std::span{&barrier, 1}));
}

} // namespace strobe::flowlog::compiler
