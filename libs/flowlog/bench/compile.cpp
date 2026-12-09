#include "strobe/flowlog/flowlog.hpp"
#include "strobe/flowlog/repr/flowlog.hpp"
#include <benchmark/benchmark.h>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <vector>

namespace {

namespace flowlog = strobe::flowlog;
namespace repr = strobe::flowlog::repr;

enum class Backend { Frontend, Repr };
enum class Workload { Empty, Chain, ForkJoin, Feedback };

template <Backend backend> struct Recording {
  template <typename T>
  using Object = std::conditional_t<backend == Backend::Frontend,
                                    flowlog::Object<T>, repr::Object<T>>;

  static void begin() {
    if constexpr (backend == Backend::Frontend) {
      flowlog::begin();
    } else {
      repr::begin();
    }
  }

  static void fork() {
    if constexpr (backend == Backend::Frontend) {
      flowlog::fork();
    } else {
      repr::fork();
    }
  }

  template <typename T> static Object<T> external(const char *name) {
    if constexpr (backend == Backend::Frontend) {
      return flowlog::external<T>(name);
    } else {
      return repr::external<T>(name);
    }
  }

  static strobe::jit::Dylib end(std::uint32_t depth) {
    if constexpr (backend == Backend::Frontend) {
      return flowlog::end({.pipeline_depth = depth});
    } else {
      return repr::end({.pipeline_depth = depth});
    }
  }
};

template <typename API>
void output(const typename API::template Object<int> &value) {
  const auto dst = API::template external<int *>("output");
  op([](const int &v, int *&dst) noexcept { *dst = v; }, value, dst);
}

template <typename API, Workload workload> void record(std::size_t count) {
  if constexpr (workload != Workload::Empty) {
    const auto input = API::template external<int>("input");

    if constexpr (workload == Workload::Chain) {
      auto value = input;
      for (std::size_t i = 0; i < count; ++i) {
        value = op([](const int &v) noexcept { return v + 1; }, value);
      }
      output<API>(value);
    } else if constexpr (workload == Workload::ForkJoin) {
      std::vector<typename API::template Object<int>> terms;
      terms.reserve(count);
      for (std::size_t i = 0; i < count; ++i) {
        API::fork();
        terms.push_back(op([](const int &v) noexcept { return 2 * v; }, input));
      }

      API::fork();
      const typename API::template Object<int> sum = 0;
      for (auto term : terms) {
        op([](int &sum, const int &term) noexcept { sum += term; }, sum, term);
      }
      output<API>(sum);
    } else {
      const auto total =
          static_op([](const int &v) noexcept { return v; }, input);
      const auto buffered =
          static_op([](const int &v) noexcept { return v; }, input);
      for (std::size_t i = 0; i < count; ++i) {
        API::fork();
        const auto term =
            op([](const int &v) noexcept { return v + 1; }, input);
        op(
            [](int &total, int &buffered, const int &v) noexcept {
              total += v;
              buffered += v;
            },
            total, buffered, term);
      }

      const auto value =
          op([](const int &a, const int &b) noexcept { return a + b; }, total,
             buffered);
      output<API>(value);
      discard(buffered);
    }
  }
}

template <Backend backend, Workload workload>
void compile(benchmark::State &state) {
  using API = Recording<backend>;
  using Clock = std::chrono::steady_clock;
  const auto count = static_cast<std::size_t>(state.range(0));
  const auto depth = static_cast<std::uint32_t>(state.range(1));
  double recording_ms = 0;
  double image_bytes = 0;

  for (auto iteration : state) {
    (void)iteration;
    const auto start = Clock::now();
    API::begin();
    record<API, workload>(count);
    const auto recorded = Clock::now();
    const auto dylib = API::end(depth);
    const auto compiled = Clock::now();
    state.SetIterationTime(
        std::chrono::duration<double>(compiled - recorded).count());
    recording_ms +=
        std::chrono::duration<double, std::milli>(recorded - start).count();
    image_bytes += static_cast<double>(dylib.bytes().size());
  }

  state.counters["record_ms"] =
      benchmark::Counter(recording_ms, benchmark::Counter::kAvgIterations);
  state.counters["image_bytes"] =
      benchmark::Counter(image_bytes, benchmark::Counter::kAvgIterations);
}

void sizes(benchmark::internal::Benchmark *bench) {
  bench->Args({8, 2})->Args({32, 2})->Args({128, 2});
}

void feedback(benchmark::internal::Benchmark *bench) {
  bench->Args({8, 1})->Args({8, 3})->Args({32, 1})->Args({32, 3});
}

BENCHMARK_TEMPLATE(compile, Backend::Frontend, Workload::Empty)
    ->Args({0, 2})
    ->UseManualTime()
    ->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(compile, Backend::Repr, Workload::Empty)
    ->Args({0, 2})
    ->UseManualTime()
    ->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(compile, Backend::Frontend, Workload::Chain)
    ->Apply(sizes)
    ->UseManualTime()
    ->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(compile, Backend::Repr, Workload::Chain)
    ->Apply(sizes)
    ->UseManualTime()
    ->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(compile, Backend::Frontend, Workload::ForkJoin)
    ->Apply(sizes)
    ->UseManualTime()
    ->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(compile, Backend::Repr, Workload::ForkJoin)
    ->Apply(sizes)
    ->UseManualTime()
    ->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(compile, Backend::Frontend, Workload::Feedback)
    ->Apply(feedback)
    ->UseManualTime()
    ->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(compile, Backend::Repr, Workload::Feedback)
    ->Apply(feedback)
    ->UseManualTime()
    ->Unit(benchmark::kMillisecond);

} // namespace

BENCHMARK_MAIN();
