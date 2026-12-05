#pragma once

#include <cstddef>
#include <cstdint>

namespace strobe::flowlog {

using JobHandle = std::uint64_t;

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

} // namespace strobe::flowlog
