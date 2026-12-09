#include "strobe/flowlog/abi.hpp"
#ifdef STROBE_FLOWLOG_TEST_REPR
#include "strobe/flowlog/repr/flowlog.hpp"
#define FlowlogHost FlowlogRepr
#else
#include "strobe/flowlog/flowlog.hpp"
#endif

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

#ifdef STROBE_FLOWLOG_TEST_REPR
namespace recording = strobe::flowlog::repr;
#else
namespace recording = strobe::flowlog;
#endif
namespace flowlog = strobe::flowlog;
using strobe::jit::LoadedDylib;

// Execute ready jobs in reverse submission order to exercise the dependency
// ABI.
class Schedule {
public:
  flowlog::JobHandle acquire() {
    const auto id = m_jobs.size();
    m_jobs.emplace_back();
    return id;
  }

  void complete(flowlog::JobHandle id) { m_jobs.at(id).complete = true; }

  bool completed(flowlog::JobHandle id) const { return m_jobs.at(id).complete; }

  void submit(const LoadedDylib &dylib) {
    flowlog::SubmitInfo runtime{
        .scheduler = this,
        .acquire =
            [](void *state) noexcept {
              return static_cast<Schedule *>(state)->acquire();
            },
        .add_dependency =
            [](void *state, flowlog::JobHandle job,
               flowlog::JobHandle dependency) noexcept {
              auto &jobs = static_cast<Schedule *>(state)->m_jobs;
              jobs.at(job).dependencies.push_back(dependency);
            },
        .submit =
            [](void *state, flowlog::JobHandle job, flowlog::JobEntry entry,
               void *argument) noexcept {
              auto &pending = static_cast<Schedule *>(state)->m_jobs.at(job);
              pending.entry = entry;
              pending.argument = argument;
            },
    };
    dylib.get("submit")(&runtime);
  }

  void run_ready() {
    const auto ready = [&](const Job &job) {
      return job.entry && !job.complete &&
             std::ranges::all_of(job.dependencies, [&](flowlog::JobHandle id) {
               return completed(id);
             });
    };
    auto next = std::find_if(m_jobs.rbegin(), m_jobs.rend(), ready);
    while (next != m_jobs.rend()) {
      next->entry(next->argument);
      next->complete = true;
      next = std::find_if(m_jobs.rbegin(), m_jobs.rend(), ready);
    }
  }

  void drain() {
    run_ready();
    EXPECT_TRUE(std::ranges::all_of(m_jobs, &Job::complete));
  }

private:
  struct Job {
    std::vector<flowlog::JobHandle> dependencies;
    flowlog::JobEntry entry = nullptr;
    void *argument = nullptr;
    bool complete = false;
  };

  std::vector<Job> m_jobs;
};

template <typename T>
void bind(const LoadedDylib &dylib, const char *name, T value) {
  flowlog::BindInfo binding{name, &value, sizeof(T)};
  dylib.get("bind")(&binding);
}

flowlog::JobHandle touch(const LoadedDylib &dylib, const char *name,
                         flowlog::JobHandle next = flowlog::no_job) {
  flowlog::TouchInfo info{name, next};
  dylib.get("touch")(&info);
  return info.jid;
}

void record_int_output(const recording::Object<int> &value) {
  const auto output = recording::external<int *>("output");
  recording::op([](const int &value, int *&out) noexcept { *out = value; }, value,
              output);
}

void expect_fork_scheduling(bool fork_between) {
  recording::begin();
  const auto left = recording::external<int *>("left");
  recording::op([](int *&value) noexcept { *value = 1; }, left);
  if (fork_between) {
    recording::fork();
  }
  const auto right = recording::external<int *>("right");
  recording::op([](int *&value) noexcept { *value = 2; }, right);
  const auto dylib = recording::end().open();
  int left_value = 0;
  int right_value = 0;
  bind(dylib, "left", &left_value);
  bind(dylib, "right", &right_value);

  Schedule schedule;
  const auto gate = schedule.acquire();
  EXPECT_EQ(touch(dylib, "left", gate), flowlog::no_job);
  schedule.submit(dylib);
  schedule.run_ready();
  EXPECT_EQ(left_value, 0);
  EXPECT_EQ(right_value, fork_between ? 2 : 0);

  schedule.complete(gate);
  schedule.drain();
  EXPECT_EQ(left_value, 1);
  EXPECT_EQ(right_value, 2);
}

TEST(FlowlogHost, ForkAllowsIndependentWorkToRun) {
  expect_fork_scheduling(true);
}

TEST(FlowlogHost, IndependentInstructionsStayTogetherWithoutFork) {
  expect_fork_scheduling(false);
}

TEST(FlowlogHost, ForkedFanInWaitsForBothProducers) {
  recording::begin();
  const auto left = recording::external<int *>("left");
  const auto lhs =
      recording::op([](int *const &p) noexcept { return *p + 1; }, left);
  recording::fork();
  const auto right = recording::external<int *>("right");
  const auto rhs =
      recording::op([](int *const &p) noexcept { return *p * 2; }, right);
  recording::fork();
  const auto sum = recording::op(
      [](const int &a, const int &b) noexcept { return a + b; }, lhs, rhs);
  record_int_output(sum);
  const auto program = recording::end();

  for (const char *name : {"left", "right"}) {
    SCOPED_TRACE(name);
    const auto dylib = program.open();
    int left_value = 5;
    int right_value = 7;
    int output = -1;
    bind(dylib, "left", &left_value);
    bind(dylib, "right", &right_value);
    bind(dylib, "output", &output);

    Schedule schedule;
    const auto gate = schedule.acquire();
    touch(dylib, name, gate);
    schedule.submit(dylib);
    schedule.run_ready();
    EXPECT_EQ(output, -1);

    schedule.complete(gate);
    schedule.drain();
    EXPECT_EQ(output, 20);
  }
}

strobe::jit::Dylib compile_reader_pair() {
  recording::begin();
  const auto input = recording::external<int *>("input");
  recording::fork();
  const auto left = recording::external<int *>("left");
  recording::op([](int *const &p, int *&out) noexcept { *out = *p + 1; }, input,
              left);
  recording::fork();
  const auto right = recording::external<int *>("right");
  recording::op([](int *const &p, int *&out) noexcept { *out = *p + 2; }, input,
              right);
  return recording::end();
}

TEST(FlowlogHost, TouchWaitsForBothReadersOfAnExternal) {
  const auto program = compile_reader_pair();
  for (bool block_left : {false, true}) {
    const char *name = block_left ? "left" : "right";
    SCOPED_TRACE(name);
    const auto dylib = program.open();
    int input_value = 8;
    int left_value = 0;
    int right_value = 0;
    bind(dylib, "input", &input_value);
    bind(dylib, "left", &left_value);
    bind(dylib, "right", &right_value);

    Schedule schedule;
    const auto gate = schedule.acquire();
    touch(dylib, name, gate);
    schedule.submit(dylib);
    const auto done = touch(dylib, "input");
    ASSERT_NE(done, flowlog::no_job);
    schedule.run_ready();
    EXPECT_EQ(left_value, block_left ? 0 : 9);
    EXPECT_EQ(right_value, block_left ? 10 : 0);
    EXPECT_FALSE(schedule.completed(done));

    schedule.complete(gate);
    schedule.drain();
    EXPECT_EQ(left_value, 9);
    EXPECT_EQ(right_value, 10);
    EXPECT_TRUE(schedule.completed(done));
  }
}

TEST(FlowlogHost, ExternalPreconditionGatesEveryFirstReader) {
  const auto dylib = compile_reader_pair().open();
  int input = -1;
  int left = 0;
  int right = 0;
  bind(dylib, "input", &input);
  bind(dylib, "left", &left);
  bind(dylib, "right", &right);

  Schedule schedule;
  const auto ready = schedule.acquire();
  touch(dylib, "input", ready);
  schedule.submit(dylib);
  schedule.run_ready();
  EXPECT_EQ(left, 0);
  EXPECT_EQ(right, 0);

  input = 8;
  schedule.complete(ready);
  schedule.drain();
  EXPECT_EQ(left, 9);
  EXPECT_EQ(right, 10);
}

TEST(FlowlogHost, TouchOrdersAHostUpdateBetweenSubmits) {
  recording::begin();
  const auto input = recording::external<int *>("input");
  const auto value =
      recording::op([](int *const &p) noexcept { return *p; }, input);
  recording::fork();
  record_int_output(value);
  const auto dylib = recording::end().open();
  int input_value = 7;
  int output = -1;
  bind(dylib, "input", &input_value);
  bind(dylib, "output", &output);

  Schedule schedule;
  schedule.submit(dylib);
  const auto update = schedule.acquire();
  const auto prior_read = touch(dylib, "input", update);
  ASSERT_NE(prior_read, flowlog::no_job);
  schedule.submit(dylib);
  schedule.run_ready();
  ASSERT_TRUE(schedule.completed(prior_read));
  EXPECT_EQ(output, 7);

  input_value = 13;
  schedule.complete(update);
  schedule.drain();
  EXPECT_EQ(output, 13);
}

TEST(FlowlogHost, TouchReplacesAndClearsPendingDependencies) {
  recording::begin();
  const auto output = recording::external<int *>("output");
  recording::op([](int *&value) noexcept { ++*value; }, output);
  const auto dylib = recording::end().open();
  int value = 0;
  bind(dylib, "output", &value);

  Schedule schedule;
  const auto original = schedule.acquire();
  const auto replacement = schedule.acquire();
  EXPECT_EQ(touch(dylib, "output", original), flowlog::no_job);
  EXPECT_EQ(touch(dylib, "output", replacement), original);
  schedule.submit(dylib);
  schedule.run_ready();
  EXPECT_EQ(value, 0);

  schedule.complete(replacement);
  schedule.run_ready();
  EXPECT_EQ(value, 1);
  EXPECT_FALSE(schedule.completed(original));

  const auto pending = schedule.acquire();
  const auto first_submit = touch(dylib, "output", pending);
  ASSERT_NE(first_submit, flowlog::no_job);
  EXPECT_TRUE(schedule.completed(first_submit));
  EXPECT_EQ(touch(dylib, "output"), pending);
  schedule.submit(dylib);
  schedule.run_ready();
  EXPECT_EQ(value, 2);
  EXPECT_FALSE(schedule.completed(pending));

  schedule.complete(original);
  schedule.complete(pending);
  schedule.drain();
}

void expect_lazy_static(bool discard, const std::array<int, 6> &expected) {
  recording::begin();
  const auto input = recording::external<int *>("input");
  const auto value =
      recording::static_op([](int *const &p) noexcept { return *p; }, input);
  record_int_output(value);
  if (discard) {
    recording::discard(value);
  }
  const auto dylib = recording::end().open();
  int input_value = 0;
  int output = -1;
  bind(dylib, "input", &input_value);
  bind(dylib, "output", &output);

  Schedule schedule;
  for (std::size_t i = 0; i < expected.size(); ++i) {
    input_value = 10 + static_cast<int>(i);
    schedule.submit(dylib);
    schedule.drain();
    EXPECT_EQ(output, expected[i]) << "submit " << i;
  }
}

TEST(FlowlogHost, LazyStaticKeepsItsFirstInput) {
  expect_lazy_static(false, {10, 10, 10, 10, 10, 10});
}

TEST(FlowlogHost, DiscardedLazyStaticInitializesEachSlotOnce) {
  expect_lazy_static(true, {10, 11, 10, 11, 10, 11});
}

TEST(FlowlogHost, RotatingAndStableLazyStaticsInitializeIndependently) {
  recording::begin();
  const auto input = recording::external<int *>("input");
  const auto rotating =
      recording::static_op([](int *const &p) noexcept { return *p; }, input);
  const auto stable =
      recording::static_op([](int *const &p) noexcept { return *p; }, input);
  const auto encoded = recording::op(
      [](const int &a, const int &b) noexcept { return 100 * a + b; }, rotating,
      stable);
  record_int_output(encoded);
  recording::discard(rotating);
  const auto dylib = recording::end().open();
  int input_value = 0;
  int output = -1;
  bind(dylib, "input", &input_value);
  bind(dylib, "output", &output);

  Schedule schedule;
  constexpr std::array expected{1010, 1110, 1010, 1110, 1010, 1110};
  for (std::size_t i = 0; i < expected.size(); ++i) {
    input_value = 10 + static_cast<int>(i);
    schedule.submit(dylib);
    schedule.drain();
    EXPECT_EQ(output, expected[i]) << "submit " << i;
  }
}

TEST(FlowlogHost, InitChainPopulatesEverySlotOfADiscardedStatic) {
  recording::begin();
  const recording::Object<int> seed = 4;
  const auto base =
      recording::op([](const int &v) noexcept { return 2 * v; }, seed);
  const auto counter =
      recording::static_op([](const int &v) noexcept { return v + 1; }, base);
  recording::op([](int &value) noexcept { ++value; }, counter);
  record_int_output(counter);
  recording::discard(counter);
  const auto dylib = recording::end({.pipeline_depth = 3}).open();
  int output = -1;
  bind(dylib, "output", &output);

  Schedule schedule;
  for (int expected : {10, 10, 10, 11, 11, 11, 12}) {
    schedule.submit(dylib);
    schedule.drain();
    EXPECT_EQ(output, expected);
  }
}

TEST(FlowlogHost, MidSubmitDiscardPreservesCurrentValueAndOrdering) {
  recording::begin();
  const auto counter = recording::static_op([]() noexcept { return 0; });
  recording::op([](int &value) noexcept { ++value; }, counter);
  recording::discard(counter);
  recording::fork();
  const auto output = recording::external<int *>("output");
  recording::op([](const int &value, int *&out) noexcept { *out++ = value; },
              counter, output);
  const auto dylib = recording::end().open();
  constexpr std::array expected{1, 2, 3, 4, 5, 6};
  std::array<int, expected.size()> values{};
  bind(dylib, "output", values.data());

  Schedule schedule;
  for (std::size_t i = 0; i < values.size(); ++i) {
    schedule.submit(dylib);
  }
  schedule.drain();
  EXPECT_EQ(values, expected);
}

TEST(FlowlogHost, AutomaticSlotsWaitForBlockedReadersBeforeReuse) {
  for (const std::uint32_t depth : {1U, 3U}) {
    SCOPED_TRACE(depth);
    recording::begin();
    const auto sequence = recording::external<int *>("sequence");
    const auto value =
        recording::op([](int *&next) noexcept { return ++*next; }, sequence);
    recording::fork();
    const auto blocked = recording::external<int *>("blocked");
    const auto append = [](const int &v, int *&out) noexcept { *out++ = v; };
    recording::op(append, value, blocked);
    recording::fork();
    const auto ready = recording::external<int *>("ready");
    recording::op(append, value, ready);
    const auto dylib = recording::end({.pipeline_depth = depth}).open();
    constexpr std::array expected{1, 2, 3, 4, 5, 6, 7};
    std::array<int, expected.size()> blocked_values{};
    std::array<int, expected.size()> ready_values{};
    int next = 0;
    bind(dylib, "sequence", &next);
    bind(dylib, "blocked", blocked_values.data());
    bind(dylib, "ready", ready_values.data());

    Schedule schedule;
    const auto gate = schedule.acquire();
    touch(dylib, "blocked", gate);
    for (std::size_t i = 0; i < expected.size(); ++i) {
      schedule.submit(dylib);
    }
    schedule.run_ready();
    EXPECT_EQ(next, static_cast<int>(depth));
    EXPECT_EQ(blocked_values.front(), 0);

    schedule.complete(gate);
    schedule.drain();
    EXPECT_EQ(blocked_values, expected);
    EXPECT_EQ(ready_values, expected);
  }
}

TEST(FlowlogHost, CopiedObjectHandlesAliasWithinOneOperation) {
  recording::begin();
  const recording::Object<int> original = 3;
  const auto alias = original;
  recording::op(
      [](int &first, const int &second) noexcept {
        ++first;
        first += second;
      },
      original, alias);
  record_int_output(original);
  const auto dylib = recording::end().open();
  int output = -1;
  bind(dylib, "output", &output);

  Schedule schedule;
  schedule.submit(dylib);
  schedule.drain();
  EXPECT_EQ(output, 8);
}

TEST(FlowlogHost, CloneKeepsValueFromBeforeAForkedWrite) {
  recording::begin();
  const recording::Object<int> original = 7;
  const auto copied = recording::clone(original);
  recording::fork();
  recording::op([](int &value) noexcept { value += 4; }, original);
  recording::fork();
  const auto result = recording::op(
      [](const int &before, const int &after) noexcept {
        return 100 * before + after;
      },
      copied, original);
  record_int_output(result);
  const auto dylib = recording::end().open();
  int output = -1;
  bind(dylib, "output", &output);

  Schedule schedule;
  schedule.submit(dylib);
  schedule.drain();
  EXPECT_EQ(output, 711);
}

void expect_forked_write_waits_for_readers(bool static_storage) {
  recording::begin();
  const auto value = static_storage
                         ? recording::static_op([]() noexcept { return 7; })
                         : recording::Object<int>{7};
  const auto observe = [](const int &value, int *&out) noexcept {
    *out = value;
  };
  recording::fork();
  const auto left = recording::external<int *>("left");
  recording::op(observe, value, left);
  recording::fork();
  const auto right = recording::external<int *>("right");
  recording::op(observe, value, right);
  recording::fork();
  const auto written = recording::external<int *>("written");
  recording::op(
      [](int &value, int *&out) noexcept {
        value = 42;
        *out = value;
      },
      value, written);
  const auto program = recording::end();

  for (bool block_left : {false, true}) {
    const char *name = block_left ? "left" : "right";
    SCOPED_TRACE(name);
    const auto dylib = program.open();
    int left_value = -1;
    int right_value = -1;
    int written_value = -1;
    bind(dylib, "left", &left_value);
    bind(dylib, "right", &right_value);
    bind(dylib, "written", &written_value);

    Schedule schedule;
    const auto gate = schedule.acquire();
    touch(dylib, name, gate);
    schedule.submit(dylib);
    schedule.run_ready();
    EXPECT_EQ(left_value, block_left ? -1 : 7);
    EXPECT_EQ(right_value, block_left ? 7 : -1);
    EXPECT_EQ(written_value, -1);

    schedule.complete(gate);
    schedule.drain();
    EXPECT_EQ(left_value, 7);
    EXPECT_EQ(right_value, 7);
    EXPECT_EQ(written_value, 42);
  }
}

TEST(FlowlogHost, ForkedWriteWaitsForBothEarlierReaders) {
  expect_forked_write_waits_for_readers(true);
}

TEST(FlowlogHost, AutomaticSlotReuseKeepsForkedReadersIndependent) {
  expect_forked_write_waits_for_readers(false);
}

struct LifetimeLog {
  int constructions = 0;
  int uses = 0;
  int destructions = 0;
  int premature_destructions = 0;
};

struct TrackedObject {
  explicit TrackedObject(LifetimeLog &log) noexcept : log(&log) {
    ++log.constructions;
  }

  TrackedObject(TrackedObject &&other) noexcept
      : log(std::exchange(other.log, nullptr)) {}

  ~TrackedObject() noexcept {
    if (log) {
      ++log->destructions;
      log->premature_destructions += log->uses != log->constructions;
    }
  }

  LifetimeLog *log;
};

TEST(FlowlogHost, AutomaticObjectsAreDestroyedAfterTheirFinalUse) {
  recording::begin();
  const auto state = recording::external<LifetimeLog *>("state");
  const auto tracked = recording::op(
      [](LifetimeLog *&log) noexcept { return TrackedObject{*log}; }, state);
  recording::fork();
  recording::op(
      [](const TrackedObject &, LifetimeLog *&log) noexcept { ++log->uses; },
      tracked, state);
  const auto dylib = recording::end().open();
  LifetimeLog log;
  bind(dylib, "state", &log);

  Schedule schedule;
  for (int submit = 1; submit <= 3; ++submit) {
    schedule.submit(dylib);
    schedule.drain();
    EXPECT_EQ(log.constructions, submit);
    EXPECT_EQ(log.uses, submit);
    EXPECT_EQ(log.destructions, submit);
    EXPECT_EQ(log.premature_destructions, 0);
  }
}

TEST(FlowlogHost, DestructorWaitsForABlockedFinalReader) {
  recording::begin();
  const auto state = recording::external<LifetimeLog *>("state");
  const auto tracked = recording::op(
      [](LifetimeLog *&log) noexcept { return TrackedObject{*log}; }, state);
  recording::fork();
  recording::op(
      [](const TrackedObject &, LifetimeLog *&log) noexcept { ++log->uses; },
      tracked, state);
  recording::fork();
  const auto output = recording::external<int *>("output");
  recording::op([](const TrackedObject &object,
                 int *&out) noexcept { *out = object.log->constructions; },
              tracked, output);
  const auto dylib = recording::end().open();
  int value = -1;
  LifetimeLog log;
  bind(dylib, "state", &log);
  bind(dylib, "output", &value);

  Schedule schedule;
  const auto gate = schedule.acquire();
  touch(dylib, "output", gate);
  schedule.submit(dylib);
  schedule.run_ready();
  EXPECT_EQ(log.constructions, 1);
  EXPECT_EQ(log.uses, 1);
  EXPECT_EQ(log.destructions, 0);
  EXPECT_EQ(value, -1);

  schedule.complete(gate);
  schedule.drain();
  EXPECT_EQ(value, 1);
  EXPECT_EQ(log.destructions, 1);
  EXPECT_EQ(log.premature_destructions, 0);
}

TEST(FlowlogHost, EmptyRecordingCanSubmitRepeatedly) {
  recording::begin();
  const auto dylib = recording::end().open();
  Schedule schedule;
  schedule.submit(dylib);
  schedule.submit(dylib);
  schedule.drain();
}

TEST(FlowlogHost, ReopeningDylibStartsWithFreshStaticState) {
  recording::begin();
  const auto counter = recording::static_op([]() noexcept { return 0; });
  recording::op([](int &value) noexcept { ++value; }, counter);
  record_int_output(counter);
  const auto program = recording::end();

  for (int load = 0; load < 2; ++load) {
    const auto dylib = program.open();
    int output = -1;
    bind(dylib, "output", &output);
    Schedule schedule;
    schedule.submit(dylib);
    schedule.drain();
    EXPECT_EQ(output, 1);
    schedule.submit(dylib);
    schedule.drain();
    EXPECT_EQ(output, 2);
  }
}

struct FrameInput {
  int delta;
  int seed;
};

struct FrameResult {
  int seed;
  int running;
  int rotating;

  bool operator==(const FrameResult &) const = default;
};

TEST(FlowlogHost, PipelinedFramesKeepStableAndRotatingHistories) {
  constexpr std::uint32_t depth = 3;
  constexpr std::array inputs{
      FrameInput{3, 10},  FrameInput{-2, 20},  FrameInput{5, 30},
      FrameInput{4, 40},  FrameInput{1, 50},   FrameInput{-3, 60},
      FrameInput{2, 70},  FrameInput{6, 80},   FrameInput{-4, 90},
      FrameInput{7, 100}, FrameInput{-1, 110}, FrameInput{8, 120},
  };
  recording::begin();
  const auto input = recording::external<const FrameInput *>("input");
  const auto frame = recording::op(
      [](const FrameInput *&cursor) noexcept { return *cursor++; }, input);

  recording::fork();
  const auto running_total = recording::static_op([]() noexcept { return 10; });
  const auto running = recording::op(
      [](int &total, const FrameInput &frame) noexcept {
        return total += frame.delta;
      },
      running_total, frame);

  recording::fork();
  const auto slot_total = recording::static_op(
      [](const FrameInput &frame) noexcept { return frame.seed; }, frame);
  const auto rotating = recording::op(
      [](int &total, const FrameInput &frame) noexcept {
        return total += 2 * frame.delta;
      },
      slot_total, frame);
  recording::discard(slot_total);

  recording::fork();
  const auto output = recording::external<FrameResult *>("output");
  recording::op(
      [](const FrameInput &frame, const int &running, const int &rotating,
         FrameResult *&out) noexcept {
        *out++ = {frame.seed, running, rotating};
      },
      frame, running, rotating, output);
  const auto dylib = recording::end({.pipeline_depth = depth}).open();
  std::array<FrameResult, inputs.size()> actual{};
  bind(dylib, "input", inputs.data());
  bind(dylib, "output", actual.data());

  Schedule schedule;
  const auto output_ready = schedule.acquire();
  touch(dylib, "output", output_ready);
  for (std::size_t i = 0; i < inputs.size(); ++i) {
    schedule.submit(dylib);
  }
  schedule.run_ready();
  EXPECT_EQ(actual, decltype(actual){});
  schedule.complete(output_ready);
  schedule.drain();

  int total = 10;
  std::array<int, depth> slot_totals{};
  for (std::size_t i = 0; i < inputs.size(); ++i) {
    const auto &frame = inputs[i];
    auto &slot = slot_totals[i % depth];
    if (i < depth) {
      slot = frame.seed;
    }
    slot += 2 * frame.delta;
    total += frame.delta;
    const FrameResult expected{frame.seed, total, slot};
    EXPECT_EQ(actual[i], expected) << "submit " << i;
  }
}

struct MoveCount {
  int moves = 0;
  int destructions = 0;
};

struct MoveObserved {
  explicit MoveObserved(MoveCount *log) noexcept : log(log) {}
  MoveObserved(MoveObserved &&other) noexcept : log(other.log) { ++log->moves; }
  ~MoveObserved() { ++log->destructions; }

  MoveCount *log;
};

TEST(FlowlogHost, ConstructsPrvalueDirectlyInResourceStorage) {
  recording::begin();
  const auto log = recording::external<MoveCount *>("log");
  recording::op([](MoveCount *const &log) noexcept { return MoveObserved{log}; },
                log);
  const auto dylib = recording::end().open();
  MoveCount counts;
  bind(dylib, "log", &counts);

  Schedule schedule;
  schedule.submit(dylib);
  schedule.drain();
  EXPECT_EQ(counts.moves, 0);
  EXPECT_EQ(counts.destructions, 1);
}

TEST(FlowlogHost, ReadsCurrentSlotValueBeforeMutation) {
  recording::begin();
  const auto counter = recording::static_op([]() noexcept { return 0; });
  const auto before = recording::clone(counter);
  recording::op([](int &value) noexcept { ++value; }, counter);
  record_int_output(before);
  recording::discard(counter);
  const auto dylib = recording::end().open();
  int output = -1;
  bind(dylib, "output", &output);

  Schedule schedule;
  for (int expected : {0, 0, 1, 1, 2, 2}) {
    schedule.submit(dylib);
    schedule.drain();
    EXPECT_EQ(output, expected);
  }
}

TEST(FlowlogHost, RotatingInitializerReadsStateOnEachSlotsFirstSubmit) {
  recording::begin();
  const auto counter = recording::static_op([]() noexcept { return 0; });
  const auto sampled = recording::static_op(
      [](const int &value) noexcept { return value; }, counter);
  recording::op([](int &value) noexcept { ++value; }, counter);
  record_int_output(sampled);
  recording::discard(sampled);
  const auto dylib = recording::end().open();
  int output = -1;
  bind(dylib, "output", &output);

  Schedule schedule;
  for (int expected : {0, 1, 0, 1, 0, 1}) {
    schedule.submit(dylib);
    schedule.drain();
    EXPECT_EQ(output, expected);
  }
}

struct alignas(128) Aligned {
  int value;
};

TEST(FlowlogHost, PreservesOverAlignedResourceAddresses) {
  recording::begin();
  const auto input = recording::external<int>("input");
  const auto value = recording::op(
      [](const int &v) noexcept { return Aligned{v}; }, input);
  recording::fork();
  const auto result = recording::op(
      [](const Aligned &v) noexcept {
        return reinterpret_cast<std::uintptr_t>(&v) % alignof(Aligned) == 0
                   ? v.value
                   : -1;
      },
      value);
  record_int_output(result);
  const auto dylib = recording::end({.pipeline_depth = 3}).open();
  int output = -1;
  bind(dylib, "input", 9);
  bind(dylib, "output", &output);

  Schedule schedule;
  for (int i = 0; i < 6; ++i) {
    output = 0;
    schedule.submit(dylib);
    schedule.drain();
    EXPECT_EQ(output, 9);
  }
}

#ifndef STROBE_FLOWLOG_TEST_REPR

TEST(FlowlogStructured, ExecutesNestedLoopAndBranch) {
  flowlog::begin();
  const auto input = flowlog::external<int>("count");
  const auto output = flowlog::external<int *>("output");
  const auto count = flowlog::clone(input);
  const flowlog::Object<int> sum = 0;
  flowlog::loop(count);
  const auto odd =
      flowlog::op([](const int &n) noexcept { return n % 2 != 0; }, count);
  flowlog::when(odd);
  flowlog::begin_block();
  flowlog::op([](int &sum, const int &n) noexcept { sum += n; }, sum, count);
  flowlog::end_block();
  flowlog::otherwise();
  flowlog::op([](int &sum, const int &n) noexcept { sum += 10 * n; }, sum,
              count);
  flowlog::end_block();
  flowlog::op([](int &n) noexcept { --n; }, count);
  flowlog::end_block();
  flowlog::op([](const int &sum, int *&out) noexcept { *out++ = sum; }, sum,
              output);
  const auto program = flowlog::end();

  for (const auto &[n, expected] : {std::pair{0, 0}, std::pair{4, 64}}) {
    std::array<int, 3> values{-1, -1, -1};
    const auto dylib = program.open();
    bind(dylib, "count", n);
    bind(dylib, "output", values.data());
    Schedule schedule;
    for (std::size_t i = 0; i < values.size(); ++i) {
      schedule.submit(dylib);
    }
    schedule.drain();
    EXPECT_EQ(values, (decltype(values){expected, expected, expected}));
  }
}

TEST(FlowlogStructured, DestroysEachLoopIterationBeforeReconstruction) {
  flowlog::begin();
  const auto state = flowlog::external<LifetimeLog *>("log");
  const flowlog::Object<int> count = 3;
  flowlog::loop(count);
  const auto value = flowlog::op(
      [](LifetimeLog *const &log) noexcept { return TrackedObject{*log}; },
      state);
  flowlog::op(
      [](const TrackedObject &value, int &n) noexcept {
        ++value.log->uses;
        value.log->premature_destructions +=
            value.log->destructions != value.log->constructions - 1;
        --n;
      },
      value, count);
  flowlog::end_block();
  const auto dylib = flowlog::end().open();
  LifetimeLog log;
  bind(dylib, "log", &log);

  Schedule schedule;
  for (int n = 3; n <= 6; n += 3) {
    schedule.submit(dylib);
    schedule.drain();
    EXPECT_EQ(log.constructions, n);
    EXPECT_EQ(log.uses, n);
    EXPECT_EQ(log.destructions, n);
    EXPECT_EQ(log.premature_destructions, 0);
  }
}

TEST(FlowlogStructured, SkippedLazyConstructionLeavesNoLiveObject) {
  flowlog::begin();
  const auto state = flowlog::external<LifetimeLog *>("state");
  const auto flag = flowlog::external<bool>("flag");
  flowlog::when(flag);
  const auto value = flowlog::static_op(
      [](LifetimeLog *const &log) noexcept { return TrackedObject{*log}; },
      state);
  flowlog::op([](const TrackedObject &value) noexcept { ++value.log->uses; },
              value);
  flowlog::discard(value);
  flowlog::otherwise();
  // Both paths discard the same logical resource. Only the first constructs it.
  flowlog::discard(value);
  flowlog::end_block();
  const auto program = flowlog::end();

  const auto run = [&](bool take_branch) {
    LifetimeLog log;
    {
      const auto dylib = program.open();
      bind(dylib, "state", &log);
      bind(dylib, "flag", take_branch);
      Schedule schedule;
      schedule.submit(dylib);
      schedule.drain();
      EXPECT_EQ(log.constructions, take_branch ? 1 : 0);
      EXPECT_EQ(log.uses, take_branch ? 1 : 0);
      EXPECT_EQ(log.destructions, 0);
    }
    EXPECT_EQ(log.destructions, take_branch ? 1 : 0);
  };
  run(false);
  run(true);
}

TEST(FlowlogStructured, RejectsUnclosedRegionAndAllowsNextRecording) {
  flowlog::begin();
  const flowlog::Object<bool> flag = false;
  flowlog::when(flag);
  EXPECT_THROW(flowlog::end(), std::invalid_argument);

  flowlog::begin();
  EXPECT_FALSE(flowlog::end().bytes().empty());
}

TEST(FlowlogHost, SupportsCapturedLiteralsAndVoidPointerObjects) {
  flowlog::begin();
  const auto output = flowlog::external<int *>("output");
  const flowlog::Object<void *> none = nullptr;
  const auto value = flowlog::op(
      [constant = 42](void *const &ptr) noexcept { return ptr ? 0 : constant; },
      none);
  flowlog::op([](const int &value, int *&out) noexcept { *out = value; }, value,
              output);
  const auto dylib = flowlog::end().open();
  int output_value = 0;
  bind(dylib, "output", &output_value);
  Schedule schedule;
  schedule.submit(dylib);
  schedule.drain();
  EXPECT_EQ(output_value, 42);
}

#endif

} // namespace
