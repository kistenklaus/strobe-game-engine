#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>

namespace strobe::flowlog {

using JobHandle = std::uint64_t;

static constexpr JobHandle no_job = std::numeric_limits<JobHandle>::max();

using JobEntry = void (*)(void *argument) noexcept;

struct SubmitInfo {
  void *scheduler;
  JobHandle (*acquire)(void *scheduler) noexcept;
  void (*add_dependency)(void *scheduler, JobHandle job,
                         JobHandle dependency) noexcept;
  void (*submit)(void *scheduler, JobHandle job, JobEntry entry,
                 void *argument) noexcept;
};

struct BindInfo {
  const char *name;
  void *ptr;
  size_t size;
};

struct TouchInfo {
  const char *name;
  JobHandle jid; // Swapped with the external's stored handle on a match.
};

} // namespace strobe::flowlog
