#pragma once

#include "strobe/flowlog/compiler/materialize_device_definitions.hpp"
#include "strobe/flowlog/frontend/intrinsics/structs.hpp"
#include <cstdint>
#include <limits>
#include <span>

namespace strobe::flowlog::compiler {

inline void plan_device_memory(SIR &sir, const DDIR &ddir) {
  ZoneScopedN("flowlog::plan_device_memory");
  constexpr intrinsics::lifetime lifetime{
      .begin = 0, .end = std::numeric_limits<std::uint32_t>::max()};
  detail::materialize_device_definitions(
      sir, ddir, ast::IntrinsicKind::LifetimeOf,
      std::as_bytes(std::span{&lifetime, 1}));
}

} // namespace strobe::flowlog::compiler
