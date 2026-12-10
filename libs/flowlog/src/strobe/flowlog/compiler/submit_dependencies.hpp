#pragma once

#include "strobe/flowlog/abi.hpp"
#include "strobe/jit/jit.hpp"
#include <algorithm>
#include <cstddef>

namespace strobe::flowlog::compiler::detail {

struct AddDependenciesCall {
  const SubmitInfo *runtime;
  const JobHandle *job;
  JobHandle *prerequisites;
  std::size_t count;
};

inline jit::FnCapture capture_add_dependencies() noexcept {
  return jit::capture([](void *argument) noexcept {
    const auto &call = *static_cast<const AddDependenciesCall *>(argument);
    auto *registered = call.prerequisites;
    for (std::size_t i = 0; i < call.count; ++i) {
      const auto dependency = call.prerequisites[i];
      if (dependency == no_job ||
          std::find(call.prerequisites, registered, dependency) != registered) {
        continue;
      }

      // Different resource slots can publish the same actual scheduler handle.
      *registered++ = dependency;
      call.runtime->add_dependency(call.runtime->scheduler, *call.job,
                                   dependency);
    }
  });
}

} // namespace strobe::flowlog::compiler::detail
