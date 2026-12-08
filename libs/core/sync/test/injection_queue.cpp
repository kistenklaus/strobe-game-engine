#include <strobe/core/sync/injection_queue.hpp>

#include <gtest/gtest.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <thread>

namespace {

TEST(InjectionQueue, ClaimsEveryJobOnceAcrossWraparound) {
  using namespace std::chrono_literals;

  strobe::sync::allocator allocator;
  strobe::sync::injection_queue queue{&allocator, 4};
  std::array<std::atomic<unsigned>, 16384> claims{};
  std::atomic<bool> done{false};
  const auto claim = [](void *job) {
    static_cast<std::atomic<unsigned> *>(job)->fetch_add(
        1, std::memory_order_relaxed);
  };

  std::array<std::thread, 4> thieves;
  for (auto &thief : thieves) {
    thief = std::thread([&] {
      while (!done.load(std::memory_order_relaxed)) {
        if (void *job = queue.steal()) {
          claim(job);
        } else {
          std::this_thread::yield();
        }
      }
    });
  }

  const auto deadline = std::chrono::steady_clock::now() + 2s;
  std::size_t submitted = 0;
  while (submitted < claims.size() &&
         std::chrono::steady_clock::now() < deadline) {
    if (queue.push(&claims[submitted])) {
      ++submitted;
    } else {
      std::this_thread::yield();
    }
  }
  done.store(true, std::memory_order_relaxed);
  for (auto &thief : thieves) {
    thief.join();
  }
  while (void *job = queue.steal()) {
    claim(job);
  }

  ASSERT_EQ(submitted, claims.size());
  for (std::size_t i = 0; i < claims.size(); ++i) {
    ASSERT_EQ(claims[i].load(std::memory_order_relaxed), 1u) << "Job " << i;
  }
}

} // namespace
