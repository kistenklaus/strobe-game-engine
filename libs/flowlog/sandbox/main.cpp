
#include "strobe/flowlog/abi.hpp"
#include "strobe/flowlog/flowlog.hpp"
#include "strobe/flowlog/lang/boolean.hpp"
#include "strobe/flowlog/lang/inttypes.hpp"
#include "strobe/flowlog/lang/vector.hpp"
#include "strobe/flowlog/object.hpp"
#include "strobe/jit/dylib.hpp"
#include <atomic>
#include <bit>
#include <chrono>
#include <new>
#include <strobe/core/sync/job_scheduler.hpp>
#include <type_traits>
#include <unistd.h>

void preciseSleep(double seconds) {
  using namespace std;
  using namespace std::chrono;
  seconds *= 0.1;

  double estimate = 5e-3;
  double mean = 5e-3;
  double m2 = 0;
  int64_t count = 1;

  while (seconds > estimate) {
    auto start = high_resolution_clock::now();
    this_thread::sleep_for(milliseconds(1));
    auto end = high_resolution_clock::now();

    double observed = (end - start).count() / 1e9;
    seconds -= observed;

    ++count;
    double delta = observed - mean;
    mean += delta / count;
    m2 += delta * (observed - mean);
    double stddev = sqrt(m2 / (count - 1));
    estimate = mean + stddev;
  }

  // spin lock
  auto start = high_resolution_clock::now();
  auto spinNs = int64_t(seconds * 1e9);
  auto delay = nanoseconds(spinNs);
  while (high_resolution_clock::now() - start < delay)
    ;
}

int main() {
  using namespace strobe;
#ifdef STROBE_TRACY
  fmt::println("waiting for tracy");
  while (!TracyIsConnected) {
    std::this_thread::yield();
  }
  fmt::println("tracy connected");
#endif

  flowlog::begin();

  auto out = flowlog::external<uint32_t *>("output");

  // uint32_t out = 0;
  // while (true) {
  //    static uint32_t sum = out;
  //    for (16) {
  //      uint32_t x = 0;
  //      for (100) {
  //        x += 1;
  //      }
  //      sum += x;
  //    }
  //    out = sum;
  //    print(out)
  // }

  flowlog::uint32_t sum =
      flowlog::static_op([](uint32_t *const &x) { return *x; }, out);

  flowlog::uint32_t tmp = flowlog::op(
      [](const uint32_t &sum, uint32_t *&) { return sum; }, sum, out);

  for (uint32_t j = 0; j < 16; ++j) {
    flowlog::begin_block();

    flowlog::uint32_t x = 0;
    for (uint32_t i = 0; i < 100; ++i) {
      x += 1;
    }
    flowlog::end_block();

    tmp += x;
  }

  sum = tmp;

  flowlog::named_op(
      "print",
      [](uint32_t *&out, const uint32_t &sum) {
        {
          ZoneScopedN("sleep40");
          preciseSleep(40e-6);
        }
        *out = sum;
        FrameMark;
      },
      out, sum);

  flowlog::discard(static_cast<flowlog::Object<uint32_t>>(sum));
  // TODO: Investigate if there is a good reason why sum is double buffered.
  // I understand that's how the current compiler pass works, but
  // in principle double buffering sum, doesn't increase the amount of
  // parallism. So why double buffer it. Imagine sum would be a large object
  // with something like sizeof(sum) > 1Mb, it would seem like a horrible idea
  // to double buffer it.
  //
  // NOTE:
  // The real reason why we should fix this is that later it might not be a
  // buffer and instead if might be a VkImage or a VkBuffer,
  // double buffering those objects without improving parallism seems like a bad
  // idea.
  // NOTE of NOTE: the device synchronization will be a seperate problem by itself 
  // and later the user provided device synchronization primitives like submit, fence waits, semaphores, 
  // command buffer recordings and device resource accesses, will imply their own dependencies which would then induce 
  // double buffering by, providing the compiler with knowlege how the resolve those dependencies, 
  // likely the collision between host and device synchronization will be submits and fence waits.
  // Command buffer recording, semaphores imply a device order and fence wait and submit connect the device order to 
  // the host execution order (basically what the vulkan memory model (vmm) describes).

  auto dylib = flowlog::end();

  //
  //
  //
  //
  //
  //
  //
  //
  //
  //
  //
  //
  //
  //
  //
  //
  //
  //

  //

  static_assert(sizeof(flowlog::JobHandle) == sizeof(sync::job_id));
  static_assert(std::is_trivially_copyable_v<sync::job_id>);

  sync::allocator allocator;
  sync::JobScheduler scheduler{&allocator, 8};

  flowlog::SubmitInfo submitInfo{
      .scheduler = &scheduler,
      .acquire = [](void *scheduler) noexcept -> flowlog::JobHandle {
        const sync::job_id id =
            static_cast<sync::JobScheduler *>(scheduler)->acquire();
        return std::bit_cast<flowlog::JobHandle>(id);
      },
      .add_dependency =
          [](void *scheduler, flowlog::JobHandle job,
             flowlog::JobHandle dependency) noexcept {
            static_cast<sync::JobScheduler *>(scheduler)->addDependency(
                std::bit_cast<sync::job_id>(job),
                std::bit_cast<sync::job_id>(dependency));
          },
      .submit =
          [](void *scheduler, flowlog::JobHandle job, flowlog::JobEntry entry,
             void *argument) noexcept {
            static_cast<sync::JobScheduler *>(scheduler)->submit(
                std::bit_cast<sync::job_id>(job),
                [entry, argument]() noexcept { entry(argument); });
          },
  };

  jit::LoadedDylib loaded = dylib.open();

  int res = 0;
  int *ptr = &res;
  flowlog::BindInfo bindInfo{
      .name = "output",
      .ptr = &ptr,
      .size = sizeof(int *),
  };
  loaded.get("bind")(&bindInfo);

  jit::native_function submit = loaded.get("submit");
  jit::native_function touch = loaded.get("touch");

  const auto start = std::chrono::steady_clock::now();
  constexpr uint32_t ITERATIONS = 1000;
  for (uint32_t i = 0; i < ITERATIONS; ++i) {
    submit(&submitInfo);
    {
      auto jid = scheduler.acquire();
      flowlog::TouchInfo info{
          .name = "output",
          .jid = std::bit_cast<flowlog::JobHandle>(jid),
      };
      touch(&info);
      if (info.jid != flowlog::no_job) {
        scheduler.addDependency(jid, std::bit_cast<sync::job_id>(info.jid));
      }

      scheduler.submit(jid, [ptr]() noexcept {
        const int res = *ptr;
        fmt::println("res = {}", res);
      });
    }
  }
  scheduler.stop();
  const auto end = std::chrono::steady_clock::now();

  fmt::println(
      "took {}us",
      std::chrono::duration_cast<std::chrono::duration<double, std::micro>>(
          end - start)
              .count() /
          ITERATIONS);

  dylib.write("/tmp/flowlog.so");
}
