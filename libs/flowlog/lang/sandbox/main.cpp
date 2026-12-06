
#include "strobe/flowlog/abi.hpp"
#include "strobe/flowlog/device/device.hpp"
#include "strobe/flowlog/intr/intr.hpp"
#include "strobe/flowlog/lang.hpp"
#include "strobe/flowlog/object.hpp"
#include "strobe/jit/dylib.hpp"
#include <atomic>
#include <bit>
#include <chrono>
#include <new>
#include <strobe/core/sync/job_scheduler.hpp>
#include <type_traits>
#include <unistd.h>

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

  auto out = flowlog::external<int *>("output");

  flowlog::Object<int> sum = 0;

  for (uint32_t j = 0; j < 16; ++j) {

    flowlog::fork();

    flowlog::Object<int> x = 0;
    for (uint32_t i = 0; i < 100; ++i) {
      flowlog::op([](int &x) noexcept { x += 1; }, x);
    }

    flowlog::fork();

    flowlog::op([](int &sum, const int &x) noexcept { sum += x; }, sum, x);
  }

  flowlog::named_op(
      "print",
      [](int *&out, const int &sum) {
        *out = sum;
        // fmt::println("sum = {}", sum);
      },
      out, sum);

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
