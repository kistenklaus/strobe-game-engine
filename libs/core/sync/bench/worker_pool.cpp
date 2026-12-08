#include <strobe/core/sync/worker_pool.hpp>

#include <benchmark/benchmark.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <semaphore>

namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

struct BurstCompletion {
  std::atomic<uint32_t> remaining{0};
  std::binary_semaphore done{0};

  void finish_job() noexcept {
    if (remaining.fetch_sub(1, std::memory_order_acq_rel) == 1) {
      done.release();
    }
  }
};

struct EmptyJob {
  BurstCompletion &completion;

  void operator()(auto *) const noexcept { completion.finish_job(); }
};

void BM_WorkerPoolSubmitBurst(benchmark::State &state) {
  constexpr uint32_t jobs_per_burst = 64;

  strobe::sync::allocator allocator;
  BurstCompletion completion;
  EmptyJob job{completion};
  strobe::sync::WorkerPool<EmptyJob> pool{
      &allocator, static_cast<uint32_t>(state.range(0))};

  const auto submit_burst = [&] {
    completion.remaining.store(jobs_per_burst, std::memory_order_relaxed);
    for (uint32_t i = 0; i < jobs_per_burst; ++i) {
      pool.submit(&allocator, &job);
    }
    completion.done.acquire();
  };

  submit_burst();
  for (auto _ : state) {
    submit_burst();
  }

  state.SetItemsProcessed(state.iterations() * jobs_per_burst);
}

struct TimedJob {
  BurstCompletion *completion;
  Clock::time_point enqueued;
  Clock::duration start_wait;

  void operator()(auto *) noexcept {
    const auto started = Clock::now();
    start_wait = started - enqueued;
    while (Clock::now() - started < 80us) {
    }
    completion->finish_job();
  }
};

void BM_WorkerPoolBurstStartLatency(benchmark::State &state) {
  strobe::sync::allocator allocator;
  BurstCompletion completion;
  std::array<TimedJob, 16> jobs{};
  for (auto &job : jobs) {
    job.completion = &completion;
  }
  strobe::sync::WorkerPool<TimedJob> pool{
      &allocator, static_cast<uint32_t>(state.range(0))};

  const auto submit_burst = [&] {
    completion.remaining.store(static_cast<uint32_t>(jobs.size()),
                               std::memory_order_relaxed);
    for (auto &job : jobs) {
      job.enqueued = Clock::now();
      pool.submit(&allocator, &job);
    }
    completion.done.acquire();
  };

  submit_burst();
  Clock::duration worst_wait{};
  for (auto _ : state) {
    submit_burst();
    const auto wait =
        std::ranges::max_element(jobs, {}, &TimedJob::start_wait)->start_wait;
    worst_wait = std::max(worst_wait, wait);
    state.SetIterationTime(std::chrono::duration<double>(wait).count());
  }

  state.counters["worst_wait_us"] =
      std::chrono::duration<double, std::micro>(worst_wait).count();
}

BENCHMARK(BM_WorkerPoolSubmitBurst)
    ->Arg(1)
    ->Arg(4)
    ->Arg(8)
    ->UseRealTime()
    ->Unit(benchmark::kMicrosecond);

BENCHMARK(BM_WorkerPoolBurstStartLatency)
    ->Arg(2)
    ->Arg(4)
    ->Arg(8)
    ->UseManualTime()
    ->Unit(benchmark::kMicrosecond);

} // namespace

BENCHMARK_MAIN();
