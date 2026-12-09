#include "strobe/flowlog/abi.hpp"
#include "strobe/flowlog/flowlog.hpp"
#include "strobe/flowlog/object.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <gtest/gtest.h>
#include <utility>
#include <vector>

namespace {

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

void record_int_output(const flowlog::Object<int> &value) {
  const auto output = flowlog::external<int *>("output");
  flowlog::op([](const int &value, int *&out) noexcept { *out = value; }, value,
              output);
}

void expect_fork_scheduling(bool fork_between) {
  flowlog::begin();
  const auto left = flowlog::external<int *>("left");
  flowlog::op([](int *&value) noexcept { *value = 1; }, left);
  if (fork_between) {
    flowlog::fork();
  }
  const auto right = flowlog::external<int *>("right");
  flowlog::op([](int *&value) noexcept { *value = 2; }, right);
  const auto dylib = flowlog::end().open();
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
  flowlog::begin();
  const auto left = flowlog::external<int *>("left");
  const auto lhs =
      flowlog::op([](int *const &p) noexcept { return *p + 1; }, left);
  flowlog::fork();
  const auto right = flowlog::external<int *>("right");
  const auto rhs =
      flowlog::op([](int *const &p) noexcept { return *p * 2; }, right);
  flowlog::fork();
  const auto sum = flowlog::op(
      [](const int &a, const int &b) noexcept { return a + b; }, lhs, rhs);
  record_int_output(sum);
  const auto program = flowlog::end();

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
  flowlog::begin();
  const auto input = flowlog::external<int *>("input");
  flowlog::fork();
  const auto left = flowlog::external<int *>("left");
  flowlog::op([](int *const &p, int *&out) noexcept { *out = *p + 1; }, input,
              left);
  flowlog::fork();
  const auto right = flowlog::external<int *>("right");
  flowlog::op([](int *const &p, int *&out) noexcept { *out = *p + 2; }, input,
              right);
  return flowlog::end();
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
  flowlog::begin();
  const auto input = flowlog::external<int *>("input");
  const auto value =
      flowlog::op([](int *const &p) noexcept { return *p; }, input);
  flowlog::fork();
  record_int_output(value);
  const auto dylib = flowlog::end().open();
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
  flowlog::begin();
  const auto output = flowlog::external<int *>("output");
  flowlog::op([](int *&value) noexcept { ++*value; }, output);
  const auto dylib = flowlog::end().open();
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
  flowlog::begin();
  const auto input = flowlog::external<int *>("input");
  const auto value =
      flowlog::static_op([](int *const &p) noexcept { return *p; }, input);
  record_int_output(value);
  if (discard) {
    flowlog::discard(value);
  }
  const auto dylib = flowlog::end().open();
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
  flowlog::begin();
  const auto input = flowlog::external<int *>("input");
  const auto rotating =
      flowlog::static_op([](int *const &p) noexcept { return *p; }, input);
  const auto stable =
      flowlog::static_op([](int *const &p) noexcept { return *p; }, input);
  const auto encoded = flowlog::op(
      [](const int &a, const int &b) noexcept { return 100 * a + b; }, rotating,
      stable);
  record_int_output(encoded);
  flowlog::discard(rotating);
  const auto dylib = flowlog::end().open();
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
  flowlog::begin();
  const flowlog::Object<int> seed = 4;
  const auto base =
      flowlog::op([](const int &v) noexcept { return 2 * v; }, seed);
  const auto counter =
      flowlog::static_op([](const int &v) noexcept { return v + 1; }, base);
  flowlog::op([](int &value) noexcept { ++value; }, counter);
  record_int_output(counter);
  flowlog::discard(counter);
  const auto dylib = flowlog::end({.pipeline_depth = 3}).open();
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
  flowlog::begin();
  const auto counter = flowlog::static_op([]() noexcept { return 0; });
  flowlog::op([](int &value) noexcept { ++value; }, counter);
  flowlog::discard(counter);
  flowlog::fork();
  const auto output = flowlog::external<int *>("output");
  flowlog::op([](const int &value, int *&out) noexcept { *out++ = value; },
              counter, output);
  const auto dylib = flowlog::end().open();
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
    flowlog::begin();
    const auto sequence = flowlog::external<int *>("sequence");
    const auto value =
        flowlog::op([](int *&next) noexcept { return ++*next; }, sequence);
    flowlog::fork();
    const auto blocked = flowlog::external<int *>("blocked");
    const auto append = [](const int &v, int *&out) noexcept { *out++ = v; };
    flowlog::op(append, value, blocked);
    flowlog::fork();
    const auto ready = flowlog::external<int *>("ready");
    flowlog::op(append, value, ready);
    const auto dylib = flowlog::end({.pipeline_depth = depth}).open();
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
  flowlog::begin();
  const flowlog::Object<int> original = 3;
  const auto alias = original;
  flowlog::op(
      [](int &first, const int &second) noexcept {
        ++first;
        first += second;
      },
      original, alias);
  record_int_output(original);
  const auto dylib = flowlog::end().open();
  int output = -1;
  bind(dylib, "output", &output);

  Schedule schedule;
  schedule.submit(dylib);
  schedule.drain();
  EXPECT_EQ(output, 8);
}

TEST(FlowlogHost, CloneKeepsValueFromBeforeAForkedWrite) {
  flowlog::begin();
  const flowlog::Object<int> original = 7;
  const auto copied = flowlog::clone(original);
  flowlog::fork();
  flowlog::op([](int &value) noexcept { value += 4; }, original);
  flowlog::fork();
  const auto result = flowlog::op(
      [](const int &before, const int &after) noexcept {
        return 100 * before + after;
      },
      copied, original);
  record_int_output(result);
  const auto dylib = flowlog::end().open();
  int output = -1;
  bind(dylib, "output", &output);

  Schedule schedule;
  schedule.submit(dylib);
  schedule.drain();
  EXPECT_EQ(output, 711);
}

void expect_forked_write_waits_for_readers(bool static_storage) {
  flowlog::begin();
  const auto value = static_storage
                         ? flowlog::static_op([]() noexcept { return 7; })
                         : flowlog::Object<int>{7};
  const auto observe = [](const int &value, int *&out) noexcept {
    *out = value;
  };
  flowlog::fork();
  const auto left = flowlog::external<int *>("left");
  flowlog::op(observe, value, left);
  flowlog::fork();
  const auto right = flowlog::external<int *>("right");
  flowlog::op(observe, value, right);
  flowlog::fork();
  const auto written = flowlog::external<int *>("written");
  flowlog::op(
      [](int &value, int *&out) noexcept {
        value = 42;
        *out = value;
      },
      value, written);
  const auto program = flowlog::end();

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
  flowlog::begin();
  const auto state = flowlog::external<LifetimeLog *>("state");
  const auto tracked = flowlog::op(
      [](LifetimeLog *&log) noexcept { return TrackedObject{*log}; }, state);
  flowlog::fork();
  flowlog::op(
      [](const TrackedObject &, LifetimeLog *&log) noexcept { ++log->uses; },
      tracked, state);
  const auto dylib = flowlog::end().open();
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
  flowlog::begin();
  const auto state = flowlog::external<LifetimeLog *>("state");
  const auto tracked = flowlog::op(
      [](LifetimeLog *&log) noexcept { return TrackedObject{*log}; }, state);
  flowlog::fork();
  flowlog::op(
      [](const TrackedObject &, LifetimeLog *&log) noexcept { ++log->uses; },
      tracked, state);
  flowlog::fork();
  const auto output = flowlog::external<int *>("output");
  flowlog::op([](const TrackedObject &object,
                 int *&out) noexcept { *out = object.log->constructions; },
              tracked, output);
  const auto dylib = flowlog::end().open();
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
  flowlog::begin();
  const auto dylib = flowlog::end().open();
  Schedule schedule;
  schedule.submit(dylib);
  schedule.submit(dylib);
  schedule.drain();
}

TEST(FlowlogHost, ReopeningDylibStartsWithFreshStaticState) {
  flowlog::begin();
  const auto counter = flowlog::static_op([]() noexcept { return 0; });
  flowlog::op([](int &value) noexcept { ++value; }, counter);
  record_int_output(counter);
  const auto program = flowlog::end();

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
  flowlog::begin();
  const auto input = flowlog::external<const FrameInput *>("input");
  const auto frame = flowlog::op(
      [](const FrameInput *&cursor) noexcept { return *cursor++; }, input);

  flowlog::fork();
  const auto running_total = flowlog::static_op([]() noexcept { return 10; });
  const auto running = flowlog::op(
      [](int &total, const FrameInput &frame) noexcept {
        return total += frame.delta;
      },
      running_total, frame);

  flowlog::fork();
  const auto slot_total = flowlog::static_op(
      [](const FrameInput &frame) noexcept { return frame.seed; }, frame);
  const auto rotating = flowlog::op(
      [](int &total, const FrameInput &frame) noexcept {
        return total += 2 * frame.delta;
      },
      slot_total, frame);
  flowlog::discard(slot_total);

  flowlog::fork();
  const auto output = flowlog::external<FrameResult *>("output");
  flowlog::op(
      [](const FrameInput &frame, const int &running, const int &rotating,
         FrameResult *&out) noexcept {
        *out++ = {frame.seed, running, rotating};
      },
      frame, running, rotating, output);
  const auto dylib = flowlog::end({.pipeline_depth = depth}).open();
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

} // namespace
