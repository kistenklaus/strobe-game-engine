#include "strobe/core/sync/job_scheduler.hpp"
#include "strobe/flowlog/abi.hpp"
#include "strobe/flowlog/flowlog.hpp"
#include "strobe/flowlog/lang/boolean.hpp"
#include "strobe/flowlog/lang/inttypes.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <gtest/gtest.h>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

namespace flowlog = strobe::flowlog;
namespace sync = strobe::sync;

struct Output {
  std::array<std::int64_t, 6> values{};
  size_t count = 0;
};

template <typename Counter> void record_output(const Counter &x) {
  auto output = flowlog::external<Output *>("output");
  flowlog::op(
      [](const typename Counter::runtime_type &value, Output *&out) noexcept {
        if (out->count < out->values.size()) {
          out->values[out->count] = value;
        }
        ++out->count;
      },
      x, output);
}

void record_increment_and_output(flowlog::Object<int> x) {
  flowlog::op([](int &value) noexcept { ++value; }, x);
  record_output(x);
}

flowlog::SubmitInfo submit_info(sync::JobScheduler &scheduler) {
  return {
      .scheduler = &scheduler,
      .acquire =
          [](void *scheduler) noexcept {
            const auto id =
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
}

void expect_outputs(const strobe::jit::Dylib &dylib,
                    const std::array<std::int64_t, 6> &expected) {
  auto loaded = dylib.open();
  Output output;
  auto *destination = &output;
  flowlog::BindInfo binding{"output", &destination, sizeof(destination)};
  loaded.get("bind")(&binding);

  sync::allocator allocator;
  sync::JobScheduler scheduler{&allocator, 2};
  auto runtime = submit_info(scheduler);
  const auto submit = loaded.get("submit");
  for (size_t i = 0; i < expected.size(); ++i) {
    submit(&runtime);
  }
  scheduler.stop();

  EXPECT_EQ(output.count, expected.size());
  EXPECT_EQ(output.values, expected);
}

TEST(FlowlogLang, ReinitializesAutomaticCounterOnEachSubmit) {
  flowlog::begin();
  flowlog::Object<int> x = 0;
  record_increment_and_output(x);

  expect_outputs(flowlog::end(), {1, 1, 1, 1, 1, 1});
}

TEST(FlowlogLang, PreservesStaticCounterAcrossSubmits) {
  flowlog::begin();
  auto x = flowlog::static_op([]() noexcept { return 0; });
  EXPECT_EQ(x.storage(), flowlog::intr::Storage::Static);
  record_increment_and_output(x);

  expect_outputs(flowlog::end(), {1, 2, 3, 4, 5, 6});
}

TEST(FlowlogLang, ReusesEachStaticCounterSlotAfterDiscard) {
  flowlog::begin();
  auto x = flowlog::static_op([]() noexcept { return 0; });
  record_increment_and_output(x);
  flowlog::discard(x);

  expect_outputs(flowlog::end(), {1, 1, 2, 2, 3, 3});
}

TEST(FlowlogLang, UsesConfiguredPipelineDepth) {
  flowlog::begin();
  auto x = flowlog::static_op([]() noexcept { return 0; });
  record_increment_and_output(x);
  flowlog::discard(x);

  expect_outputs(flowlog::end({.pipeline_depth = 3}), {1, 1, 1, 2, 2, 2});
}

TEST(FlowlogLang, ConvertsArgumentsToParameterObjects) {
  flowlog::begin();
  flowlog::boolean flag = false;
  flowlog::op([](bool &value, const bool &input) noexcept { value = input; },
              flag, true);
  auto initial = flowlog::static_op(
      [](const bool &value) noexcept { return value ? 42 : -1; }, flag);
  auto result = flowlog::op(
      [](const bool &value, const int &initial) noexcept {
        return value ? initial : 0;
      },
      flag, initial);
  record_output(result);

  expect_outputs(flowlog::end(), {42, 42, 42, 42, 42, 42});
}

template <typename Integer> Integer evaluate_int64_operators(Integer x) {
  x = ~((((x & -2) | 0x40) ^ 4) << 2) >> 1;
  x += 10;
  x -= 2;
  x *= 3;
  x /= 2;
  x %= (std::int64_t{1} << 41) - 1;
  x &= -4;
  x |= 1;
  x ^= 8;
  x <<= 3;
  x >>= 2;
  auto previous = x--;
  --x;
  return previous + x;
}

TEST(FlowlogLang, Int64OperatorsMatchNativeOperations) {
  constexpr std::int64_t input = (std::int64_t{1} << 40) + 60;
  const auto expected = evaluate_int64_operators(input);

  flowlog::begin();
  const auto result = evaluate_int64_operators(flowlog::int64_t{input});
  record_output(result);

  expect_outputs(flowlog::end(),
                 {expected, expected, expected, expected, expected, expected});
}

TEST(FlowlogLang, Int64CompoundAssignmentRespectsStorage) {
  flowlog::begin();
  flowlog::Object<std::int64_t> original = 3;
  auto persistent = flowlog::static_op([]() noexcept -> std::int64_t { return 0; });
  flowlog::int64_t automatic = original;
  flowlog::int64_t counter = persistent;
  automatic += 2;
  counter += 1;

  auto result = flowlog::op(
      [](const std::int64_t &before, const std::int64_t &after,
         const std::int64_t &count) noexcept {
        return 100 * before + 10 * after + count;
      },
      original, automatic, persistent);
  record_output(result);

  expect_outputs(flowlog::end(), {351, 352, 353, 354, 355, 356});
}

TEST(FlowlogLang, IntegralComparisonsProduceSymbolicBooleans) {
  flowlog::begin();
  const flowlog::int64_t low = -42;
  const flowlog::int64_t high = std::int64_t{1} << 40;
  const flowlog::uint64_t high_bit = std::uint64_t{1} << 63;

  const auto valid =
      (low == -42) && !(low == high) && (low != high) && !(-42 != low) &&
      (low < high) && !(low < low) && (low <= low) && (low <= high) &&
      !(high <= low) && (high > low) && !(high > high) && (high >= high) &&
      (high >= low) && !(low >= high) && (high_bit > 0);
  record_output(valid.into<std::int64_t>());

  expect_outputs(flowlog::end(), {1, 1, 1, 1, 1, 1});
}

TEST(FlowlogLang, WideReductionFeedsPersistentTotalAcrossSubmits) {
  constexpr int branch_count = 16;
  flowlog::begin();
  const auto frame_number = flowlog::static_op([]() noexcept { return 0; });
  const auto frame =
      flowlog::op([](int &number) noexcept { return ++number; }, frame_number);

  std::vector<flowlog::Object<int>> partials;
  for (int branch = 0; branch < branch_count; ++branch) {
    flowlog::fork();
    partials.push_back(
        flowlog::op([](const int &frame,
                       const int &i) noexcept { return (frame + i) * (i + 1); },
                    frame, branch));
  }
  const auto add = [](const int &a, const int &b) noexcept { return a + b; };
  for (std::size_t stride = 1; stride < partials.size(); stride *= 2) {
    for (std::size_t i = 0; i < partials.size(); i += 2 * stride) {
      flowlog::fork();
      partials[i] = flowlog::op(add, partials[i], partials[i + stride]);
    }
  }

  flowlog::fork();
  const auto total =
      flowlog::static_op([]() noexcept { return std::int64_t{0}; });
  flowlog::op(
      [](std::int64_t &sum, const int &value) noexcept { sum += value; }, total,
      partials.front());
  record_output(total);

  std::array<std::int64_t, 6> expected{};
  std::int64_t sum = 0;
  for (std::size_t i = 0; i < expected.size(); ++i) {
    const auto frame = static_cast<int>(i + 1);
    for (int branch = 0; branch < branch_count; ++branch) {
      sum += (frame + branch) * (branch + 1);
    }
    expected[i] = sum;
  }
  expect_outputs(flowlog::end({.pipeline_depth = 3}), expected);
}

TEST(FlowlogLang, TouchChainsRealHostJobsAcrossSchedulerSlotReuse) {
  flowlog::begin();
  const auto input = flowlog::external<std::atomic<int> *>("input");
  const auto snapshot = flowlog::op(
      [](std::atomic<int> *const &source) noexcept {
        return source->load(std::memory_order_relaxed);
      },
      input);
  flowlog::fork();
  const auto output = flowlog::external<int *>("output");
  flowlog::op([](const int &value, int *&out) noexcept { *out++ = value; },
              snapshot, output);
  const auto dylib = flowlog::end({.pipeline_depth = 3}).open();

  constexpr std::size_t frames = 2 * sync::JobScheduler::SLOT_COUNT + 1;
  std::array<int, frames> values{};
  std::atomic<int> input_value{0};
  auto *source = &input_value;
  auto *destination = values.data();
  auto bindings = std::array{
      flowlog::BindInfo{"input", &source, sizeof(source)},
      flowlog::BindInfo{"output", &destination, sizeof(destination)},
  };
  const auto bind = dylib.get("bind");
  for (auto &binding : bindings) {
    bind(&binding);
  }

  sync::allocator allocator;
  sync::JobScheduler scheduler{&allocator, 2};
  auto runtime = submit_info(scheduler);
  const auto touch = dylib.get("touch");
  const auto submit = dylib.get("submit");
  for (std::size_t i = 0; i < frames; ++i) {
    const auto update = scheduler.acquire();
    flowlog::TouchInfo handoff{"input",
                               std::bit_cast<flowlog::JobHandle>(update)};
    touch(&handoff);
    EXPECT_EQ(handoff.jid == flowlog::no_job, i == 0) << "submit " << i;
    if (handoff.jid != flowlog::no_job) {
      scheduler.addDependency(update, std::bit_cast<sync::job_id>(handoff.jid));
    }

    const auto next = static_cast<int>(i + 1);
    scheduler.submit(update, [&input_value, next]() noexcept {
      input_value.store(next, std::memory_order_relaxed);
    });
    submit(&runtime);
  }
  scheduler.stop();

  for (std::size_t i = 0; i < frames; ++i) {
    EXPECT_EQ(values[i], static_cast<int>(i + 1)) << "submit " << i;
  }
}

TEST(FlowlogLang, SerializedDylibPreservesMultishotExecution) {
  auto path =
      (std::filesystem::temp_directory_path() / "strobe-flowlog-test-XXXXXX")
          .string();
  const int file = ::mkstemp(path.data());
  ASSERT_GE(file, 0);
  struct RemoveFile {
    const std::string &path;
    ~RemoveFile() { ::unlink(path.c_str()); }
  };
  const RemoveFile cleanup{path};
  ASSERT_EQ(::close(file), 0);

  flowlog::begin();
  const auto counter = flowlog::static_op([]() noexcept { return 5; });
  record_increment_and_output(counter);
  flowlog::discard(counter);
  const auto program = flowlog::end({.pipeline_depth = 3});
  program.write(path);

  const auto restored = strobe::jit::Dylib::load(path);
  EXPECT_TRUE(std::ranges::equal(program.bytes(), restored.bytes()));
  expect_outputs(restored, {6, 6, 6, 7, 7, 7});
}

} // namespace
