#include "increment.slang.spv.hpp"
#include "strobe/flowlog/abi.hpp"
#include "strobe/flowlog/flowlog.hpp"
#include "strobe/flowlog/lang/boolean.hpp"
#include "strobe/flowlog/lang/inttypes.hpp"
#include "strobe/flowlog/object.hpp"
#include "strobe/flowlog/rhi/buffer.hpp"
#include "strobe/flowlog/rhi/command_buffer.hpp"
#include "strobe/flowlog/rhi/command_pool.hpp"
#include "strobe/flowlog/rhi/compute_shader.hpp"
#include "strobe/flowlog/rhi/device.hpp"
#include "strobe/flowlog/rhi/resource_descriptor.hpp"
#include "strobe/jit/dylib.hpp"
#include "strobe/rhi/rhi.hpp"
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
  {
    auto device = flowlog::Device::external("device");

    flowlog::Queue queue = device.get_queue();

    flowlog::ComputeShader shader = device.create_compute_shader({
        .spirv = increment_slang_spv,
    });

    flowlog::Buffer buffer = device.create_buffer(rhi::BufferInfo{
        .size = sizeof(uint32_t),
        .bufferUsage = rhi::BufferUsage::storage,
    });
    buffer.discard();

    flowlog::ResourceDescriptor descriptor =
        device.create_storage_buffer_descriptor({buffer});

    flowlog::CommandPool pool = device.create_cmdpool();
    flowlog::CommandBuffer cmd = pool.alloc();
    cmd.begin();

    cmd.bind_shader(shader);
    cmd.push(0, descriptor);
    cmd.dispatch(1);
    cmd.barrier();
    cmd.end();

    queue.submit(cmd);
  }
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

  rhi::Device device = rhi::create_device({});
  rhi::Device *pDevice = &device;
  flowlog::BindInfo bindInfo{
      .name = "device",
      .ptr = &pDevice,
      .size = sizeof(rhi::Device *),
  };
  loaded.get("bind")(&bindInfo);

  jit::native_function submit = loaded.get("submit");
  // jit::native_function touch = loaded.get("touch");

  const auto start = std::chrono::steady_clock::now();
  constexpr uint32_t ITERATIONS = 1000;
  for (uint32_t i = 0; i < ITERATIONS; ++i) {
    submit(&submitInfo);
    // {
    //   auto jid = scheduler.acquire();
    //   flowlog::TouchInfo info{
    //       .name = "output",
    //       .jid = std::bit_cast<flowlog::JobHandle>(jid),
    //   };
    //   touch(&info);
    //   if (info.jid != flowlog::no_job) {
    //     scheduler.addDependency(jid, std::bit_cast<sync::job_id>(info.jid));
    //   }
    //
    //   scheduler.submit(jid, [ptr]() noexcept {
    //     const int res = *ptr;
    //     fmt::println("res = {}", res);
    //   });
    // }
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
