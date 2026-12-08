#include <strobe/core/sync/job_scheduler.hpp>
#include <strobe/core/sync/sequencer.hpp>
#include <strobe/core/sync/worker_pool.hpp>

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <semaphore>

namespace {

struct TestJob {
  std::function<void(void *)> execute;

  void operator()(auto *context) noexcept {
    execute(static_cast<void *>(context));
  }
};

TEST(WorkerPool, ExecutesSubmittedJobs) {
  strobe::sync::allocator allocator;
  constexpr uint32_t workerCount = 4;
  strobe::sync::WorkerPool<TestJob> pool{&allocator, workerCount};

  std::atomic<uint32_t> executions = 0;
  TestJob job{[&](void *) { executions.fetch_add(1); }};

  pool.submit(&allocator, &job);
  pool.request_stop();
  pool.join();

  EXPECT_EQ(executions.load(), 1);
}

TEST(WorkerPool, IdleWorkerRunsHostJobsWhileAnotherWorkerIsBlocked) {
  using namespace std::chrono_literals;

  strobe::sync::allocator allocator;
  std::binary_semaphore blocker_started{0};
  std::binary_semaphore release_blocker{0};
  std::counting_semaphore<2> completed{0};

  TestJob blocker{[&](void *) {
    blocker_started.release();
    release_blocker.acquire();
  }};
  TestJob first{[&](void *) { completed.release(); }};
  TestJob second{[&](void *) { completed.release(); }};

  strobe::sync::WorkerPool<TestJob> pool{&allocator, 2};
  pool.submit(&allocator, &blocker);

  const bool started = blocker_started.try_acquire_for(2s);
  bool both_completed = false;
  if (started) {
    pool.submit(&allocator, &first);
    pool.submit(&allocator, &second);
    both_completed =
        completed.try_acquire_for(1s) && completed.try_acquire_for(1s);
  }

  release_blocker.release();
  pool.request_stop();
  pool.join();

  ASSERT_TRUE(started);
  EXPECT_TRUE(both_completed)
      << "Both jobs should finish before the blocked worker is released.";
}

TEST(WorkerPool, AcceptsHostJobsWhenTheInjectionQueueIsFull) {
  using namespace std::chrono_literals;
  using Pool = strobe::sync::WorkerPool<TestJob>;

  strobe::sync::allocator allocator;
  std::binary_semaphore blocker_started{0};
  std::binary_semaphore release_blocker{0};
  std::atomic<uint32_t> executions{0};
  TestJob blocker{[&](void *) {
    blocker_started.release();
    EXPECT_TRUE(release_blocker.try_acquire_for(2s));
  }};
  TestJob job{
      [&](void *) { executions.fetch_add(1, std::memory_order_relaxed); }};

  Pool pool{&allocator, 1};
  pool.submit(&allocator, &blocker);
  const bool started = blocker_started.try_acquire_for(2s);
  constexpr uint32_t jobs = Pool::DEQUE_CAPACITY + 1;
  if (started) {
    for (uint32_t i = 0; i < jobs; ++i) {
      pool.submit(&allocator, &job);
    }
  }
  release_blocker.release();
  pool.request_stop();
  pool.join();

  ASSERT_TRUE(started);
  EXPECT_EQ(executions.load(std::memory_order_relaxed), jobs);
}

TEST(JobScheduler, ExecutesJobsAfterTheirDependencies) {
  strobe::sync::allocator allocator;
  strobe::sync::JobScheduler scheduler{&allocator, 4};

  std::atomic<uint32_t> phase = 0;
  const auto first = scheduler.acquire();
  const auto second = scheduler.acquire();

  scheduler.addDependency(second, first);
  scheduler.submit(second, [&]() noexcept {
    EXPECT_EQ(phase.load(std::memory_order_acquire), 1);
    phase.store(2, std::memory_order_release);
  });
  scheduler.submit(
      first, [&]() noexcept { phase.store(1, std::memory_order_release); });

  scheduler.stop();
  EXPECT_EQ(phase.load(std::memory_order_acquire), 2);
}

TEST(JobScheduler, WaitsWithoutStoppingPersistentWorkers) {
  strobe::sync::allocator allocator;
  strobe::sync::JobScheduler scheduler{&allocator, 4};

  std::atomic<uint32_t> executions = 0;
  const auto first = scheduler.submit(
      [&]() noexcept { executions.fetch_add(1, std::memory_order_release); });
  scheduler.wait(first);
  EXPECT_EQ(executions.load(std::memory_order_acquire), 1);

  const auto second = scheduler.submit(
      [&]() noexcept { executions.fetch_add(1, std::memory_order_release); });
  scheduler.wait(second);
  scheduler.wait(first);
  EXPECT_EQ(executions.load(std::memory_order_acquire), 2);

  scheduler.stop();
}

TEST(Sequencer, OrdersConflictingLocationAccesses) {
  strobe::sync::allocator allocator;
  strobe::sync::Sequencer sequencer{&allocator, 4};
  const auto location = sequencer.alloc();

  int value = 0;
  int observed = 0;
  sequencer.submit(
      [&](strobe::sync::Sequencer::MemoryScope &scope) noexcept {
        scope.release(location);
      },
      [&]() noexcept { value = 42; });
  sequencer.submit(
      [&](strobe::sync::Sequencer::MemoryScope &scope) noexcept {
        scope.acq_rel(location);
      },
      [&]() noexcept { observed = value; });
  sequencer.fence([&](strobe::sync::Sequencer::FenceScope &scope) noexcept {
    scope.acquire(location);
  });

  EXPECT_EQ(observed, 42);
  sequencer.free(location);
}

} // namespace

int main(int argc, char **argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
