#include "strobe/flowlog/abi.hpp"
#ifdef STROBE_FLOWLOG_TEST_REPR
#include "strobe/flowlog/repr/flowlog.hpp"
#define FlowlogHost FlowlogRepr
#else
#include "strobe/flowlog/flowlog.hpp"
#include "strobe/flowlog/frontend/intrinsics/rhi.hpp"
#endif

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <future>
#include <gtest/gtest.h>
#include <initializer_list>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

#ifdef STROBE_FLOWLOG_TEST_REPR
namespace recording = strobe::flowlog::repr;
constexpr bool prunes_redundant_slots = false;
#else
namespace recording = strobe::flowlog;
constexpr bool prunes_redundant_slots = true;
#endif
namespace flowlog = strobe::flowlog;
using strobe::jit::LoadedDylib;

recording::Options host_options(std::uint32_t depth) {
#ifdef STROBE_FLOWLOG_TEST_REPR
  return {.pipeline_depth = depth};
#else
  return {.host_pipeline_depth = depth};
#endif
}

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

  std::size_t dependency_registrations(flowlog::JobHandle dependency) const {
    std::size_t count = 0;
    for (const auto &job : m_jobs) {
      count += std::ranges::count(job.dependencies, dependency);
    }
    return count;
  }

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
  recording::op([](const int &value, int *&out) noexcept { *out = value; },
                value, output);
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

TEST(FlowlogHost, RegistersSharedExternalPrerequisiteOnlyOnce) {
  recording::begin();
  const auto left = recording::external<int>("left");
  const auto right = recording::external<int>("right");
  const auto extra = recording::external<int>("extra");
  const auto output = recording::external<int *>("output");
  recording::op([](const int &a, const int &b, const int &c,
                   int *&out) noexcept { *out = a + b + c; },
                left, right, extra, output);
  const auto dylib = recording::end().open();
  int observed = 0;
  bind(dylib, "left", 10);
  bind(dylib, "right", 20);
  bind(dylib, "extra", 3);
  bind(dylib, "output", &observed);

  Schedule schedule;
  const auto shared = schedule.acquire();
  const auto distinct = schedule.acquire();
  touch(dylib, "left", shared);
  touch(dylib, "right", shared);
  touch(dylib, "extra", distinct);
  schedule.submit(dylib);
  EXPECT_EQ(schedule.dependency_registrations(shared), 1);
  EXPECT_EQ(schedule.dependency_registrations(distinct), 1);

  schedule.complete(shared);
  schedule.run_ready();
  EXPECT_EQ(observed, 0);
  schedule.complete(distinct);
  schedule.drain();
  EXPECT_EQ(observed, 33);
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
  constexpr std::array expected = prunes_redundant_slots
                                      ? std::array{10, 10, 10, 10, 10, 10}
                                      : std::array{10, 11, 10, 11, 10, 11};
  expect_lazy_static(true, expected);
}

TEST(FlowlogHost, DiscardedAndStableLazyStaticsInitializeIndependently) {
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
  constexpr std::array expected =
      prunes_redundant_slots ? std::array{1010, 1010, 1010, 1010, 1010, 1010}
                             : std::array{1010, 1110, 1010, 1110, 1010, 1110};
  for (std::size_t i = 0; i < expected.size(); ++i) {
    input_value = 10 + static_cast<int>(i);
    schedule.submit(dylib);
    schedule.drain();
    EXPECT_EQ(output, expected[i]) << "submit " << i;
  }
}

TEST(FlowlogHost, LaterSubmitWaitsForWritesFromLazyInitializer) {
  recording::begin();
  const auto state = recording::static_op([]() noexcept { return 0; });
  recording::static_op(
      [](int &value) noexcept {
        value = 7;
        return 0;
      },
      state);
  recording::fork();
  const auto snapshot = recording::clone(state);
  const auto store = [](const int &value, int *&out) noexcept {
    *out++ = value;
  };
  recording::fork();
  recording::op(store, snapshot, recording::external<int *>("left"));
  recording::fork();
  recording::op(store, snapshot, recording::external<int *>("right"));
  const auto dylib = recording::end(host_options(2)).open();
  std::array<int, 2> left{}, right{};
  bind(dylib, "left", left.data());
  bind(dylib, "right", right.data());

  Schedule schedule;
  schedule.submit(dylib);
  schedule.submit(dylib);
  schedule.drain();
  EXPECT_EQ(left, (std::array{7, 7}));
  EXPECT_EQ(right, (std::array{7, 7}));
}

TEST(FlowlogHost, LaterWriteWaitsForEveryEarlierLazyInitializerRead) {
  recording::begin();
  const auto counter = recording::static_op([]() noexcept { return 0; });
  recording::op([](int &value) noexcept { ++value; }, counter);
  const auto store = [](const int &value, int *&out) noexcept {
    *out++ = value;
  };
  const auto record_sampler = [&](const char *permit, const char *output) {
    recording::fork();
    const auto input = recording::external<int>(permit);
    const auto sample = recording::static_op(
        [](const int &value, const int &permit) noexcept {
          return permit ? value : -1;
        },
        counter, input);
    recording::fork();
    recording::op(store, sample, recording::external<int *>(output));
  };
  record_sampler("left_permit", "left_samples");
  record_sampler("right_permit", "right_samples");
  recording::fork();
  recording::op(store, counter, recording::external<int *>("counts"));
  const auto program = recording::end(host_options(2));

  for (const bool block_left : {false, true}) {
    SCOPED_TRACE(block_left);
    const auto dylib = program.open();
    std::array<int, 2> left{}, right{}, counts{};
    bind(dylib, "left_permit", 1);
    bind(dylib, "right_permit", 1);
    bind(dylib, "left_samples", left.data());
    bind(dylib, "right_samples", right.data());
    bind(dylib, "counts", counts.data());

    Schedule schedule;
    const auto gate = schedule.acquire();
    touch(dylib, block_left ? "left_permit" : "right_permit", gate);
    schedule.submit(dylib);
    schedule.submit(dylib);
    schedule.run_ready();
    EXPECT_EQ(counts, (std::array{1, 0}));
    EXPECT_EQ(block_left ? left : right, (std::array{0, 0}));
    EXPECT_EQ((block_left ? right : left)[0], 1);

    schedule.complete(gate);
    schedule.drain();
    EXPECT_EQ(counts, (std::array{1, 2}));
    EXPECT_EQ(left, (std::array{1, 1}));
    EXPECT_EQ(right, (std::array{1, 1}));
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
  const auto dylib = recording::end(host_options(3)).open();
  int output = -1;
  bind(dylib, "output", &output);

  Schedule schedule;
  constexpr std::array expected = prunes_redundant_slots
                                      ? std::array{10, 11, 12, 13, 14, 15, 16}
                                      : std::array{10, 10, 10, 11, 11, 11, 12};
  for (int value : expected) {
    schedule.submit(dylib);
    schedule.drain();
    EXPECT_EQ(output, value);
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
    const auto dylib = recording::end(host_options(depth)).open();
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

TEST(FlowlogHost, RejectsZeroPipelineDepthAndAllowsNextRecording) {
  recording::begin();
  record_int_output(recording::Object<int>{7});
  EXPECT_THROW(recording::end(host_options(0)), std::invalid_argument);

  recording::begin();
  EXPECT_FALSE(recording::end(host_options(1)).bytes().empty());
}

TEST(FlowlogHost, UnloadDestroysOnlyConstructedLazyStatics) {
  recording::begin();
  const auto state = recording::external<LifetimeLog *>("state");
  const auto value = recording::static_op(
      [](LifetimeLog *const &log) noexcept { return TrackedObject{*log}; },
      state);
  recording::op([](const TrackedObject &value) noexcept { ++value.log->uses; },
                value);
  const auto program = recording::end();

  for (int frames : {0, 3}) {
    LifetimeLog log;
    {
      const auto dylib = program.open();
      bind(dylib, "state", &log);
      Schedule schedule;
      for (int frame = 0; frame < frames; ++frame) {
        schedule.submit(dylib);
      }
      schedule.drain();
      EXPECT_EQ(log.constructions, frames > 0 ? 1 : 0);
      EXPECT_EQ(log.uses, frames);
      EXPECT_EQ(log.destructions, 0);
    }
    EXPECT_EQ(log.destructions, frames > 0 ? 1 : 0);
  }
}

struct ShutdownTrace {
  std::array<int, 2> order{};
  std::size_t count = 0;
};

struct StaticLifetime {
  ShutdownTrace *trace;
  int id;

  ~StaticLifetime() {
    if (trace->count < trace->order.size()) {
      trace->order[trace->count] = id;
    }
    ++trace->count;
  }
};

TEST(FlowlogHost, DestroysDependentStaticBeforeItsInput) {
  recording::begin();
  const auto trace = recording::external<ShutdownTrace *>("trace");
  const auto first = recording::static_op(
      [](ShutdownTrace *const &log) noexcept { return StaticLifetime{log, 1}; },
      trace);
  recording::fork();
  recording::static_op(
      [](const StaticLifetime &input) noexcept {
        return StaticLifetime{input.trace, input.id + 1};
      },
      first);
  const auto program = recording::end();

  ShutdownTrace log;
  {
    const auto dylib = program.open();
    bind(dylib, "trace", &log);
    Schedule schedule;
    schedule.submit(dylib);
    schedule.drain();
    EXPECT_EQ(log.count, 0);
  }
  EXPECT_EQ(log.count, 2);
  EXPECT_EQ(log.order, (std::array{2, 1}));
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

TEST(FlowlogHost, KeepsOverlappingRecordingsOnDifferentThreadsIsolated) {
  recording::begin();
  record_int_output(recording::Object<int>{11});

  auto other = std::async(std::launch::async, [] {
    recording::begin();
    record_int_output(recording::Object<int>{22});
    return recording::end();
  });
  const auto second = other.get();
  const auto first = recording::end();

  for (const auto &[program, expected] :
       {std::pair{&first, 11}, std::pair{&second, 22}}) {
    const auto dylib = program->open();
    int observed = -1;
    bind(dylib, "output", &observed);
    Schedule schedule;
    schedule.submit(dylib);
    schedule.drain();
    EXPECT_EQ(observed, expected);
  }
}

TEST(FlowlogHost, KeepsTwoLoadedInstancesOfTheSameProgramIsolated) {
  recording::begin();
  const auto counter = recording::static_op([]() noexcept { return 0; });
  recording::op([](int &value) noexcept { ++value; }, counter);
  record_int_output(counter);
  const auto program = recording::end();
  const auto a = program.open();
  const auto b = program.open();
  int first = -1, second = -1;
  bind(a, "output", &first);
  bind(b, "output", &second);

  Schedule first_schedule, second_schedule;
  first_schedule.submit(a);
  first_schedule.submit(a);
  second_schedule.submit(b);
  second_schedule.drain();
  EXPECT_EQ(first, -1);
  EXPECT_EQ(second, 1);
  first_schedule.drain();
  EXPECT_EQ(first, 2);
  EXPECT_EQ(second, 1);
}

TEST(FlowlogHost, DepthOneWaitsForDestructionBeforeReconstruction) {
  recording::begin();
  const auto state = recording::external<LifetimeLog *>("state");
  const auto value = recording::op(
      [](LifetimeLog *const &log) noexcept { return TrackedObject{*log}; },
      state);
  recording::fork();
  const auto left = recording::external<int *>("left");
  recording::op([](const TrackedObject &value,
                   int *&out) noexcept { *out = ++value.log->uses; },
                value, left);
  recording::fork();
  const auto right = recording::external<int *>("right");
  recording::op([](const TrackedObject &value,
                   int *&out) noexcept { *out = value.log->constructions; },
                value, right);
  const auto dylib = recording::end(host_options(1)).open();
  LifetimeLog log;
  int first = 0, second = 0;
  bind(dylib, "state", &log);
  bind(dylib, "left", &first);
  bind(dylib, "right", &second);

  Schedule schedule;
  const auto gate = schedule.acquire();
  touch(dylib, "right", gate);
  schedule.submit(dylib);
  schedule.submit(dylib);
  schedule.run_ready();
  EXPECT_EQ(first, 1);
  EXPECT_EQ(second, 0);
  EXPECT_EQ(log.constructions, 1);
  EXPECT_EQ(log.destructions, 0);

  schedule.complete(gate);
  schedule.drain();
  EXPECT_EQ(second, 2);
  EXPECT_EQ(log.constructions, 2);
  EXPECT_EQ(log.destructions, 2);
  EXPECT_EQ(log.premature_destructions, 0);
}

TEST(FlowlogHost, BlockingOneDiscardedHistoryLeavesTheOtherReady) {
  recording::begin();
  const auto left = recording::static_op([]() noexcept { return 0; });
  const auto left_output = recording::external<int *>("left");
  const auto step = [](int &value, int *&out) noexcept { *out++ = ++value; };
  recording::op(step, left, left_output);
  recording::discard(left);
  recording::fork();
  const auto right = recording::static_op([]() noexcept { return 0; });
  const auto right_output = recording::external<int *>("right");
  recording::op(step, right, right_output);
  recording::discard(right);
  constexpr std::uint32_t depth = 3;
  const auto dylib = recording::end(host_options(depth)).open();
  std::array<int, 7> first{}, second{};
  bind(dylib, "left", first.data());
  bind(dylib, "right", second.data());

  Schedule schedule;
  const auto gate = schedule.acquire();
  touch(dylib, "left", gate);
  for (std::size_t i = 0; i < first.size(); ++i) {
    schedule.submit(dylib);
  }
  schedule.run_ready();
  constexpr std::array expected = prunes_redundant_slots
                                      ? std::array{1, 2, 3, 4, 5, 6, 7}
                                      : std::array{1, 1, 1, 2, 2, 2, 3};
  EXPECT_EQ(first, decltype(first){});
  EXPECT_EQ(second, expected);

  schedule.complete(gate);
  schedule.drain();
  EXPECT_EQ(first, expected);
}

TEST(FlowlogHost, ForkedFeedbackMatchesSequentialSlotHistories) {
  using State = std::array<std::uint32_t, 4>;
  constexpr std::array steps{
      std::pair{0u, 2u}, std::pair{1u, 3u}, std::pair{2u, 1u},
      std::pair{3u, 0u}, std::pair{2u, 2u}, std::pair{0u, 1u},
      std::pair{3u, 2u}, std::pair{1u, 1u}, std::pair{2u, 0u},
  };
  const auto mix = [](std::uint32_t &dst, const std::uint32_t &src) noexcept {
    dst = (3 * dst + src + 1) % 997;
  };

  for (const std::uint32_t depth : {1u, 2u, 4u}) {
    SCOPED_TRACE(depth);
    recording::begin();
    const auto zero = []() noexcept { return std::uint32_t{0}; };
    const std::array values{
        recording::static_op(zero), recording::static_op(zero),
        recording::static_op(zero), recording::static_op(zero)};
    for (const auto [dst, src] : steps) {
      recording::fork();
      recording::op(mix, values[dst], values[src]);
    }
    recording::fork();
    const auto output = recording::external<State *>("output");
    recording::op([](const std::uint32_t &a, const std::uint32_t &b,
                     const std::uint32_t &c, const std::uint32_t &d,
                     State *&out) noexcept { *out++ = State{a, b, c, d}; },
                  values[0], values[1], values[2], values[3], output);
    recording::discard(values[2]);
    recording::discard(values[3]);
    const auto dylib = recording::end(host_options(depth)).open();
    std::array<State, 13> actual{};
    bind(dylib, "output", actual.data());

    Schedule schedule;
    for (std::size_t frame = 0; frame < actual.size(); ++frame) {
      schedule.submit(dylib);
    }
    schedule.drain();

    State expected{};
    // The carried values already order the last users before the next submit.
    std::vector<std::array<std::uint32_t, 2>> rotating(prunes_redundant_slots
                                                          ? 1
                                                          : depth);
    for (std::size_t frame = 0; frame < actual.size(); ++frame) {
      auto &slots = rotating[frame % rotating.size()];
      expected[2] = slots[0];
      expected[3] = slots[1];
      for (const auto [dst, src] : steps) {
        mix(expected[dst], expected[src]);
      }
      EXPECT_EQ(actual[frame], expected) << "submit " << frame;
      slots = {expected[2], expected[3]};
    }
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
  const auto dylib = recording::end(host_options(depth)).open();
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
  recording::op(
      [](MoveCount *const &log) noexcept { return MoveObserved{log}; }, log);
  const auto dylib = recording::end().open();
  MoveCount counts;
  bind(dylib, "log", &counts);

  Schedule schedule;
  schedule.submit(dylib);
  schedule.drain();
  EXPECT_EQ(counts.moves, 0);
  EXPECT_EQ(counts.destructions, 1);
}

struct ConstResult {
  int value;
};

TEST(FlowlogHost, ConstructsConstQualifiedPrvalue) {
  recording::begin();
  const auto object =
      recording::op([]() noexcept -> const ConstResult { return {42}; });
  static_assert(std::is_same_v<typename decltype(object)::runtime_type,
                               const ConstResult>);
  const auto value = recording::op(
      [](const ConstResult &result) noexcept { return result.value; }, object);
  record_int_output(value);
  const auto dylib = recording::end().open();
  int output = 0;
  bind(dylib, "output", &output);

  Schedule schedule;
  schedule.submit(dylib);
  schedule.drain();
  EXPECT_EQ(output, 42);
}

TEST(FlowlogHost, DirectInitializesNullPointerObject) {
  recording::begin();
  const recording::Object<int *> ptr{nullptr};
  const auto value = recording::op(
      [](int *const &value) noexcept { return value == nullptr ? 42 : -1; },
      ptr);
  record_int_output(value);
  const auto dylib = recording::end().open();
  int observed = 0;
  bind(dylib, "output", &observed);
  Schedule schedule;
  schedule.submit(dylib);
  schedule.drain();
  EXPECT_EQ(observed, 42);
}

struct IncrementOnRvalue {
  int operator()(const int &value) && noexcept { return value + 1; }
};

struct StoreOnRvalue {
  void operator()(const int &value, int *&out) && noexcept { *out = value; }
};

TEST(FlowlogHost, InvokesRvalueQualifiedOperation) {
  recording::begin();
  const recording::Object<int> input = 41;
  const auto value = recording::op(IncrementOnRvalue{}, input);
  const auto output = recording::external<int *>("output");
  recording::op(StoreOnRvalue{}, value, output);
  const auto dylib = recording::end().open();
  int observed = 0;
  bind(dylib, "output", &observed);
  Schedule schedule;
  schedule.submit(dylib);
  schedule.drain();
  EXPECT_EQ(observed, 42);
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
  constexpr std::array expected = prunes_redundant_slots
                                      ? std::array{0, 1, 2, 3, 4, 5}
                                      : std::array{0, 0, 1, 1, 2, 2};
  for (int value : expected) {
    schedule.submit(dylib);
    schedule.drain();
    EXPECT_EQ(output, value);
  }
}

TEST(FlowlogHost, DiscardedInitializerReadsStateOnEachSlotsFirstSubmit) {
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
  constexpr std::array expected = prunes_redundant_slots
                                      ? std::array{0, 0, 0, 0, 0, 0}
                                      : std::array{0, 1, 0, 1, 0, 1};
  for (int value : expected) {
    schedule.submit(dylib);
    schedule.drain();
    EXPECT_EQ(output, value);
  }
}

struct alignas(128) Aligned {
  int value;
};

TEST(FlowlogHost, PreservesOverAlignedResourceAddresses) {
  recording::begin();
  const auto input = recording::external<int>("input");
  const auto value =
      recording::op([](const int &v) noexcept { return Aligned{v}; }, input);
  recording::fork();
  const auto result = recording::op(
      [](const Aligned &v) noexcept {
        return reinterpret_cast<std::uintptr_t>(&v) % alignof(Aligned) == 0
                   ? v.value
                   : -1;
      },
      value);
  record_int_output(result);
  const auto dylib = recording::end(host_options(3)).open();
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

TEST(FlowlogHost, StableWriteWaitsForBothReadersFromPreviousSubmit) {
  recording::begin();
  const auto counter = recording::static_op([]() noexcept { return 0; });
  const auto latest = recording::external<int *>("latest");
  recording::op([](int &value, int *&out) noexcept { *out = ++value; }, counter,
                latest);
  recording::fork();
  const auto left = recording::external<int *>("left");
  const auto observe = [](const int &value, int *&out) noexcept {
    *out++ = value;
  };
  recording::op(observe, counter, left);
  recording::fork();
  const auto right = recording::external<int *>("right");
  recording::op(observe, counter, right);
  const auto program = recording::end();

  for (const char *name : {"left", "right"}) {
    SCOPED_TRACE(name);
    auto dylib = program.open();
    int number = 0;
    std::array<int, 2> left_values{}, right_values{};
    bind(dylib, "latest", &number);
    bind(dylib, "left", left_values.data());
    bind(dylib, "right", right_values.data());
    Schedule schedule;
    const auto gate = schedule.acquire();
    touch(dylib, name, gate);
    schedule.submit(dylib);
    schedule.submit(dylib);
    schedule.run_ready();
    EXPECT_EQ(number, 1);
    EXPECT_EQ(left_values[0] + right_values[0], 1);

    schedule.complete(gate);
    schedule.drain();
    EXPECT_EQ(number, 2);
    EXPECT_EQ(left_values, (std::array{1, 2}));
    EXPECT_EQ(right_values, (std::array{1, 2}));
  }
}

#ifndef STROBE_FLOWLOG_TEST_REPR

struct DeviceTrace {
  std::array<std::uintptr_t, 4> buffers{};
  std::array<std::uintptr_t, 4> descriptors{};
  std::array<unsigned, 4> waited{};
  unsigned count = 0;
};

namespace gpu = flowlog::intrinsics;

struct DeviceSlotOptions {
  bool discard = false;
  bool lazy = false;
  bool persistent_writer = false;
  gpu::Access access = gpu::shader_storage_write;
  unsigned depth = 2;
};

void expect_device_slots(DeviceSlotOptions options, unsigned buffer_slots,
                         unsigned timepoint_slots) {
  flowlog::begin();
  const auto trace = flowlog::external<DeviceTrace *>("trace");
  const auto buffer = gpu::decl_buffer();
  const auto storage =
      options.lazy ? flowlog::static_op([](DeviceTrace *const &) { return 0; }, trace)
                   : flowlog::static_op([] { return 0; });
  gpu::bind_buffer(buffer, storage._location());
  if (options.discard) {
    gpu::discard_buffer(buffer, storage._location());
  }
  const auto descriptor = flowlog::static_op(
      [](const int &buffer) -> const int * { return &buffer; }, storage);
  gpu::bind_buffer_descriptor(buffer, descriptor._location());

  const auto cmd = gpu::decl_cmdbuf();
  gpu::buffer_access(cmd, buffer, gpu::compute_shader, options.access);
  if (options.persistent_writer) {
    const auto other_buffer = gpu::decl_buffer();
    const auto other_storage = flowlog::static_op([] { return 0; });
    gpu::bind_buffer(other_buffer, other_storage._location());
    gpu::buffer_access(cmd, other_buffer, gpu::compute_shader,
                       gpu::shader_storage_write);
  }
  const auto queue = gpu::decl_queue();
  const auto timepoint = gpu::decl_timepoint();
  const auto serial = flowlog::static_op([] { return 0; });
  const auto completion = flowlog::static_op([] { return 0u; });
  gpu::bind_timepoint(timepoint, completion._location());
  gpu::fence_wait(timepoint, serial._location());
  flowlog::op([](int &, const unsigned &time, DeviceTrace *const &trace) {
    trace->waited[trace->count] = time;
  }, serial, completion, trace);
  gpu::queue_submit(queue, cmd, timepoint, serial._location());
  flowlog::op([](int &, unsigned &time, const int *const &descriptor,
                 DeviceTrace *const &trace) {
    trace->buffers[trace->count] = reinterpret_cast<std::uintptr_t>(descriptor);
    trace->descriptors[trace->count] = reinterpret_cast<std::uintptr_t>(&descriptor);
    time = ++trace->count;
  }, serial, completion, descriptor, trace);
  flowlog::discard(storage);
  flowlog::discard(completion);

  const auto dylib =
      flowlog::end({.device_pipeline_depth = options.depth}).open();
  DeviceTrace observed;
  bind(dylib, "trace", &observed);
  Schedule schedule;
  for (std::size_t i = 0; i < observed.buffers.size(); ++i) {
    schedule.submit(dylib);
  }
  schedule.drain();
  ASSERT_EQ(observed.count, observed.buffers.size());
  for (unsigned i = 0; i < observed.count; ++i) {
    EXPECT_NE(observed.buffers[i], 0u);
    EXPECT_EQ(observed.waited[i],
              i < timepoint_slots ? 0u : i - timepoint_slots + 1);
    for (unsigned j = 0; j < i; ++j) {
      EXPECT_EQ(observed.buffers[i] == observed.buffers[j],
                i % buffer_slots == j % buffer_slots);
      EXPECT_EQ(observed.descriptors[i] == observed.descriptors[j],
                i % buffer_slots == j % buffer_slots);
    }
  }
}

TEST(FlowlogDevice, PairsDiscardedBufferAndDescriptorSlots) {
  for (const bool lazy : {false, true}) {
    SCOPED_TRACE(lazy);
    expect_device_slots({.discard = true, .lazy = lazy}, 2, 2);
  }
}

TEST(FlowlogDevice, PersistentBufferHazardKeepsOneGpuFrameInFlight) {
  expect_device_slots({}, 1, 1);
  expect_device_slots({.discard = true, .persistent_writer = true}, 1, 1);
}

TEST(FlowlogDevice, ReadOnlyBuffersKeepOneSlotWithMultipleGpuFrames) {
  expect_device_slots({.discard = true, .access = gpu::shader_storage_read,
                       .depth = 3}, 1, 3);
}

struct SlotObservation {
  int value = 0;
  std::uintptr_t address = 0;
};

SlotObservation observe_slot(const int &value) noexcept {
  return {value, reinterpret_cast<std::uintptr_t>(&value)};
}

TEST(FlowlogSlotPlanning, ChecksEveryLastUserThroughTransitiveDependencies) {
  for (const bool join_both_readers : {false, true}) {
    SCOPED_TRACE(join_both_readers);
    flowlog::begin();
    const auto carried = flowlog::static_op([]() noexcept { return 0; });
    const auto previous = flowlog::clone(carried);
    flowlog::fork();
    const auto started = flowlog::external<int *>("started");
    const auto value = flowlog::op(
        [](const int &prior, int *&started) noexcept {
          ++*started;
          return prior + 1;
        },
        previous, started);

    // Keep the carried edge's sink separate from the first user of value.
    flowlog::fork();
    const auto checkpoint = flowlog::external<int *>("checkpoint");
    flowlog::op([](const int &prior, int *&out) noexcept { *out = prior; },
                previous, checkpoint);

    const auto read = [](const int &value, SlotObservation *&out) noexcept {
      *out++ = observe_slot(value);
      return value;
    };
    flowlog::fork();
    const auto left =
        flowlog::op(read, value, flowlog::external<SlotObservation *>("left"));
    flowlog::fork();
    const auto right =
        flowlog::op(read, value, flowlog::external<SlotObservation *>("right"));

    // The carried edge starts at the join, which does not access value.
    flowlog::fork();
    if (join_both_readers) {
      flowlog::op(
          [](int &next, const int &left, const int &right) noexcept {
            next = std::min(left, right);
          },
          carried, left, right);
    } else {
      flowlog::op([](int &next, const int &left) noexcept { next = left; },
                  carried, left);
    }

    int start_count = 0;
    int previous_value = -1;
    std::array<SlotObservation, 3> left_reads{}, right_reads{};
    const auto dylib = flowlog::end({.host_pipeline_depth = 2}).open();
    bind(dylib, "started", &start_count);
    bind(dylib, "checkpoint", &previous_value);
    bind(dylib, "left", left_reads.data());
    bind(dylib, "right", right_reads.data());

    Schedule schedule;
    const auto gate = schedule.acquire();
    touch(dylib, "right", gate);
    for (std::size_t i = 0; i < left_reads.size(); ++i) {
      schedule.submit(dylib);
    }
    schedule.run_ready();
    EXPECT_EQ(start_count, join_both_readers ? 1 : 2);
    EXPECT_EQ(right_reads[0].address, 0u);

    schedule.complete(gate);
    schedule.drain();
    EXPECT_EQ(previous_value, 2);
    for (std::size_t i = 0; i < left_reads.size(); ++i) {
      EXPECT_EQ(left_reads[i].value, static_cast<int>(i + 1));
      EXPECT_EQ(right_reads[i].value, left_reads[i].value);
      EXPECT_EQ(right_reads[i].address, left_reads[i].address);
    }
    if (join_both_readers) {
      EXPECT_EQ(left_reads[0].address, left_reads[1].address);
    } else {
      EXPECT_NE(left_reads[0].address, left_reads[1].address);
    }
    EXPECT_EQ(left_reads[0].address, left_reads[2].address);
  }
}

TEST(FlowlogSlotPlanning, ChecksEveryFirstUserOfADiscardedStatic) {
  for (const bool order_both_readers : {false, true}) {
    SCOPED_TRACE(order_both_readers);
    flowlog::begin();
    const auto value = flowlog::static_op([]() noexcept { return 0; });
    const auto carried = flowlog::static_op([]() noexcept { return 0; });
    const auto read_after_write =
        [](const int &value, SlotObservation *&out, const int &) noexcept {
          *out++ = observe_slot(value);
        };
    const auto left = flowlog::external<SlotObservation *>("left");
    flowlog::op(read_after_write, value, left, carried);
    flowlog::fork();
    const auto right = flowlog::external<SlotObservation *>("right");
    if (order_both_readers) {
      flowlog::op(read_after_write, value, right, carried);
    } else {
      flowlog::op(
          [](const int &value, SlotObservation *&out) noexcept {
            *out++ = observe_slot(value);
          },
          value, right);
    }
    flowlog::fork();
    const auto writes = flowlog::external<int *>("writes");
    flowlog::op(
        [](int &value, int &carried, int *&writes) noexcept {
          ++value;
          ++carried;
          ++*writes;
        },
        value, carried, writes);
    flowlog::discard(value);

    int write_count = 0;
    std::array<SlotObservation, 3> left_reads{}, right_reads{};
    const auto dylib = flowlog::end({.host_pipeline_depth = 2}).open();
    bind(dylib, "left", left_reads.data());
    bind(dylib, "right", right_reads.data());
    bind(dylib, "writes", &write_count);

    Schedule schedule;
    const auto gate = schedule.acquire();
    touch(dylib, "writes", gate);
    for (std::size_t i = 0; i < left_reads.size(); ++i) {
      schedule.submit(dylib);
    }
    schedule.run_ready();
    EXPECT_EQ(write_count, 0);
    EXPECT_EQ(left_reads[1].address, 0u);
    EXPECT_EQ(right_reads[1].address != 0, !order_both_readers);
    EXPECT_EQ(right_reads[2].address, 0u);

    schedule.complete(gate);
    schedule.drain();
    EXPECT_EQ(write_count, 3);
    const int slots = order_both_readers ? 1 : 2;
    for (std::size_t i = 0; i < left_reads.size(); ++i) {
      EXPECT_EQ(left_reads[i].value, static_cast<int>(i) / slots);
      EXPECT_EQ(right_reads[i].value, left_reads[i].value);
      EXPECT_EQ(right_reads[i].address, left_reads[i].address);
    }
    if (order_both_readers) {
      EXPECT_EQ(left_reads[0].address, left_reads[1].address);
    } else {
      EXPECT_NE(left_reads[0].address, left_reads[1].address);
    }
    EXPECT_EQ(left_reads[0].address, left_reads[2].address);
  }
}

TEST(FlowlogStructured, InitializesLoopStaticOnTheFirstTakenIteration) {
  flowlog::begin();
  const auto input = flowlog::external<int *>("input");
  const auto remaining =
      flowlog::op([](int *const &n) noexcept { return *n; }, input);
  const flowlog::Object<int> sum = 0;
  flowlog::loop(remaining);
  const auto sample =
      flowlog::static_op([](const int &n) noexcept { return n; }, remaining);
  flowlog::op(
      [](int &sum, int &n, const int &sample) noexcept {
        sum += sample;
        --n;
      },
      sum, remaining, sample);
  flowlog::end_block();
  record_int_output(sum);
  const auto dylib = flowlog::end().open();
  int input_value = 0, output = -1;
  bind(dylib, "input", &input_value);
  bind(dylib, "output", &output);

  Schedule schedule;
  for (const auto [input, expected] :
       {std::pair{0, 0}, std::pair{3, 9}, std::pair{2, 6}, std::pair{0, 0}}) {
    input_value = input;
    schedule.submit(dylib);
    schedule.drain();
    EXPECT_EQ(output, expected);
  }
}

TEST(FlowlogStructured, DestroysBranchLocalsBeforeTheNextLoopIteration) {
  flowlog::begin();
  const auto state = flowlog::external<LifetimeLog *>("state");
  const flowlog::Object<int> count = 4;
  flowlog::loop(count);
  const auto odd =
      flowlog::op([](const int &n) noexcept { return n % 2 != 0; }, count);
  flowlog::when(odd);
  const auto value = flowlog::op(
      [](LifetimeLog *const &log) noexcept { return TrackedObject{*log}; },
      state);
  flowlog::op([](const TrackedObject &value) noexcept { ++value.log->uses; },
              value);
  flowlog::otherwise();
  flowlog::op(
      [](LifetimeLog *&log) noexcept {
        log->premature_destructions += log->constructions != log->destructions;
      },
      state);
  flowlog::end_block();
  flowlog::op([](int &n) noexcept { --n; }, count);
  flowlog::end_block();
  const auto dylib = flowlog::end({.host_pipeline_depth = 1}).open();
  LifetimeLog log;
  bind(dylib, "state", &log);

  Schedule schedule;
  schedule.submit(dylib);
  schedule.submit(dylib);
  schedule.drain();
  EXPECT_EQ(log.constructions, 4);
  EXPECT_EQ(log.uses, 4);
  EXPECT_EQ(log.destructions, 4);
  EXPECT_EQ(log.premature_destructions, 0);
}

TEST(FlowlogStructured, ConditionalDiscardDoesNotRotateStaticStorage) {
  flowlog::begin();
  const auto flag = flowlog::external<bool *>("flag");
  const auto condition =
      flowlog::op([](bool *const &value) noexcept { return *value; }, flag);
  const auto counter = flowlog::static_op([]() noexcept { return 0; });
  flowlog::op([](int &value) noexcept { ++value; }, counter);
  record_int_output(counter);
  flowlog::when(condition);
  flowlog::discard(counter);
  flowlog::end_block();
  const auto dylib = flowlog::end({.host_pipeline_depth = 3}).open();
  bool discard = false;
  int output = 0;
  bind(dylib, "flag", &discard);
  bind(dylib, "output", &output);

  Schedule schedule;
  for (int expected = 1; expected <= 6; ++expected) {
    discard = expected % 2 == 0;
    schedule.submit(dylib);
    schedule.drain();
    EXPECT_EQ(output, expected);
  }
}

TEST(FlowlogStructured, SplitsAtBothBoundariesOfNestedTaskBlock) {
  flowlog::begin();
  const auto write = [](int *&value) noexcept { *value = 1; };
  const auto before = flowlog::external<int *>("before");
  const auto inside = flowlog::external<int *>("inside");
  const auto after = flowlog::external<int *>("after");
  flowlog::begin_block();
  flowlog::op(write, before);
  flowlog::begin_block();
  flowlog::op(write, inside);
  flowlog::end_block();
  flowlog::op(write, after);
  flowlog::end_block();
  const auto dylib = flowlog::end().open();
  int first = 0, second = 0, third = 0;
  bind(dylib, "before", &first);
  bind(dylib, "inside", &second);
  bind(dylib, "after", &third);

  Schedule schedule;
  const auto first_gate = schedule.acquire();
  const auto second_gate = schedule.acquire();
  touch(dylib, "before", first_gate);
  touch(dylib, "inside", second_gate);
  schedule.submit(dylib);
  schedule.run_ready();
  EXPECT_EQ((std::array{first, second, third}), (std::array{0, 0, 1}));

  schedule.complete(second_gate);
  schedule.run_ready();
  EXPECT_EQ((std::array{first, second, third}), (std::array{0, 1, 1}));

  schedule.complete(first_gate);
  schedule.drain();
  EXPECT_EQ((std::array{first, second, third}), (std::array{1, 1, 1}));
}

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
  const auto input = flowlog::external<bool *>("flag");
  const auto flag =
      flowlog::op([](bool *const &value) noexcept { return *value; }, input);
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

  const auto run = [&](std::initializer_list<bool> branches,
                       int expected_constructions, int expected_uses) {
    LifetimeLog log;
    bool flag = false;
    {
      const auto dylib = program.open();
      bind(dylib, "state", &log);
      bind(dylib, "flag", &flag);
      Schedule schedule;
      for (bool take_branch : branches) {
        flag = take_branch;
        schedule.submit(dylib);
        schedule.drain();
      }
      EXPECT_EQ(log.constructions, expected_constructions);
      EXPECT_EQ(log.uses, expected_uses);
      EXPECT_EQ(log.destructions, 0);
    }
    EXPECT_EQ(log.destructions, expected_constructions);
  };
  run({false, false}, 0, 0);
  run({false, true, false, true}, 1, 2);
  run({false, true, true, true}, 2, 3);
}

TEST(FlowlogStructured, RejectsUnclosedRegionAndAllowsNextRecording) {
  flowlog::begin();
  const flowlog::Object<bool> flag = false;
  flowlog::when(flag);
  EXPECT_THROW(flowlog::end(), std::invalid_argument);

  flowlog::begin();
  EXPECT_FALSE(flowlog::end().bytes().empty());
}

TEST(FlowlogStructured, RejectsMisplacedRegionTokens) {
  const auto orphan_else = [] { flowlog::otherwise(); };
  const auto orphan_end = [] { flowlog::end_block(); };
  const auto repeated_else = [] {
    const flowlog::Object<bool> flag = true;
    flowlog::when(flag);
    flowlog::otherwise();
    flowlog::otherwise();
    flowlog::end_block();
  };
  for (const auto invalid : {+orphan_else, +orphan_end, +repeated_else}) {
    flowlog::begin();
    invalid();
    EXPECT_THROW(flowlog::end(), std::invalid_argument);
  }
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

struct MoveOnlyCapture {
  int value;
  explicit MoveOnlyCapture(int value) : value(value) {}
  MoveOnlyCapture(const MoveOnlyCapture &) = delete;
  MoveOnlyCapture(MoveOnlyCapture &&) = default;
};

TEST(FlowlogHost, SupportsTriviallyCopyableMoveOnlyLambdaCapture) {
  flowlog::begin();
  auto lambda = [capture = MoveOnlyCapture{42}]() noexcept {
    return capture.value;
  };
  static_assert(std::is_trivially_copyable_v<decltype(lambda)>);
  const auto value = flowlog::op(std::move(lambda));
  record_int_output(value);
  const auto dylib = flowlog::end().open();
  int result = 0;
  bind(dylib, "output", &result);
  Schedule schedule;
  schedule.submit(dylib);
  schedule.drain();
  EXPECT_EQ(result, 42);
}

#endif

} // namespace
