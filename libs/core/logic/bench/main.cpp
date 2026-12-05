#include "strobe/core/logic/engine.hpp"

#include <benchmark/benchmark.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace {

using strobe::logic::Atom;
using strobe::logic::Constant;
using strobe::logic::Engine;
using strobe::logic::Fact;
using strobe::logic::Predicate;
using strobe::logic::Rule;
using strobe::logic::Term;

std::vector<Constant> make_constants(Engine<> &engine, std::size_t count) {
  std::vector<Constant> constants;
  constants.reserve(count);
  for (std::size_t i = 0; i < count; ++i) {
    constants.push_back(engine.constant());
  }
  return constants;
}

void add_transitive_closure_rules(Engine<> &engine, Predicate edge,
                                  Predicate path) {
  const Term baseX{engine.variable()};
  const Term baseY{engine.variable()};
  const std::array<Term, 2> baseArguments{baseX, baseY};
  const std::array baseBody{
      Atom{
          .predicate = edge,
          .arguments = baseArguments,
      },
  };
  engine.rule(Rule{
      .head =
          Atom{
              .predicate = path,
              .arguments = baseArguments,
          },
      .body = baseBody,
  });

  const Term x{engine.variable()};
  const Term y{engine.variable()};
  const Term z{engine.variable()};
  const std::array<Term, 2> xy{x, y};
  const std::array<Term, 2> yz{y, z};
  const std::array<Term, 2> xz{x, z};
  const std::array recursiveBody{
      Atom{
          .predicate = edge,
          .arguments = xy,
      },
      Atom{
          .predicate = path,
          .arguments = yz,
      },
  };
  engine.rule(Rule{
      .head =
          Atom{
              .predicate = path,
              .arguments = xz,
          },
      .body = recursiveBody,
  });
}

void add_chain(Engine<> &engine, Predicate edge,
               const std::vector<Constant> &nodes, std::size_t edgeCount) {
  for (std::size_t i = 0; i < edgeCount; ++i) {
    const std::array arguments{nodes[i], nodes[i + 1]};
    engine.insert(Fact{
        .predicate = edge,
        .arguments = arguments,
    });
  }
}

std::size_t count_results(Engine<> &engine, Predicate predicate,
                          const std::array<Term, 2> &arguments) {
  std::size_t count = 0;
  for ([[maybe_unused]] const auto substitution : engine.query(Atom{
           .predicate = predicate,
           .arguments = arguments,
       })) {
    ++count;
  }
  return count;
}

template <bool Cached> void BM_AssertedFactLookup(benchmark::State &state) {
  const auto factCount = static_cast<std::size_t>(state.range(0));
  Engine engine;
  const auto values = make_constants(engine, factCount);
  const Predicate present = engine.predicate(1);
  for (const Constant value : values) {
    const std::array arguments{value};
    engine.insert(Fact{
        .predicate = present,
        .arguments = arguments,
    });
  }

  const std::array queryArguments{values.back()};
  if constexpr (Cached) {
    benchmark::DoNotOptimize(engine.contains(Fact{
        .predicate = present,
        .arguments = queryArguments,
    }));
  } else {
    engine.setTableCacheLimit(0);
  }

  for (auto _ : state) {
    bool result = engine.contains(Fact{
        .predicate = present,
        .arguments = queryArguments,
    });
    benchmark::DoNotOptimize(result);
  }

  state.SetItemsProcessed(state.iterations());
}

template <bool Cached> void BM_ConflictJoin(benchmark::State &state) {
  const auto operationCount = static_cast<std::size_t>(state.range(0));
  Engine engine;
  const auto operations = make_constants(engine, operationCount);
  const auto resources =
      make_constants(engine, std::max<std::size_t>(1, operationCount / 8));
  const Predicate writes = engine.predicate(2);
  const Predicate reads = engine.predicate(2);
  const Predicate programOrder = engine.predicate(2);
  const Predicate dependency = engine.predicate(2);

  for (std::size_t i = 0; i < operationCount; ++i) {
    const Constant resource = resources[i % resources.size()];
    const std::array writeArguments{operations[i], resource};
    engine.insert(Fact{
        .predicate = writes,
        .arguments = writeArguments,
    });
    if (i == 0) {
      continue;
    }
    const Constant previousResource = resources[(i - 1) % resources.size()];
    const std::array readArguments{operations[i], previousResource};
    const std::array orderArguments{operations[i - 1], operations[i]};
    engine.insert(Fact{
        .predicate = reads,
        .arguments = readArguments,
    });
    engine.insert(Fact{
        .predicate = programOrder,
        .arguments = orderArguments,
    });
  }

  const Term before{engine.variable()};
  const Term after{engine.variable()};
  const Term resource{engine.variable()};
  const std::array<Term, 2> ordered{before, after};
  const std::array<Term, 2> writeAccess{before, resource};
  const std::array<Term, 2> readAccess{after, resource};
  const std::array body{
      Atom{
          .predicate = programOrder,
          .arguments = ordered,
      },
      Atom{
          .predicate = writes,
          .arguments = writeAccess,
      },
      Atom{
          .predicate = reads,
          .arguments = readAccess,
      },
  };
  engine.rule(Rule{
      .head =
          Atom{
              .predicate = dependency,
              .arguments = ordered,
          },
      .body = body,
  });

  const auto queryBefore = engine.variable();
  const auto queryAfter = engine.variable();
  const std::array<Term, 2> queryArguments{Term{queryBefore}, Term{queryAfter}};
  if constexpr (Cached) {
    benchmark::DoNotOptimize(count_results(engine, dependency, queryArguments));
  } else {
    engine.setTableCacheLimit(0);
  }

  std::size_t resultCount = 0;
  for (auto _ : state) {
    resultCount = count_results(engine, dependency, queryArguments);
    benchmark::DoNotOptimize(resultCount);
  }

  state.counters["answers"] = static_cast<double>(resultCount);
  state.SetItemsProcessed(state.iterations() *
                          static_cast<std::int64_t>(resultCount));
}

template <bool Cached> void BM_TransitiveClosure(benchmark::State &state) {
  const auto nodeCount = static_cast<std::size_t>(state.range(0));
  Engine engine;
  const auto nodes = make_constants(engine, nodeCount);
  const Predicate edge = engine.predicate(2);
  const Predicate path = engine.predicate(2);
  add_chain(engine, edge, nodes, nodeCount - 1);
  add_transitive_closure_rules(engine, edge, path);

  const auto destination = engine.variable();
  const std::array<Term, 2> queryArguments{Term{nodes.front()},
                                           Term{destination}};
  if constexpr (Cached) {
    benchmark::DoNotOptimize(count_results(engine, path, queryArguments));
  } else {
    engine.setTableCacheLimit(0);
  }

  std::size_t resultCount = 0;
  for (auto _ : state) {
    resultCount = count_results(engine, path, queryArguments);
    benchmark::DoNotOptimize(resultCount);
  }

  state.counters["answers"] = static_cast<double>(resultCount);
  state.SetItemsProcessed(state.iterations() *
                          static_cast<std::int64_t>(resultCount));
}

template <bool Cached>
void BM_SpecializedTransitiveClosure(benchmark::State &state) {
  const auto nodeCount = static_cast<std::size_t>(state.range(0));
  Engine engine;
  const auto nodes = make_constants(engine, nodeCount);
  const Predicate edge = engine.predicate(2);
  const Predicate path = engine.partial_order();
  add_chain(engine, edge, nodes, nodeCount - 1);

  const Term before{engine.variable()};
  const Term after{engine.variable()};
  const std::array<Term, 2> arguments{before, after};
  const std::array body{Atom{.predicate = edge, .arguments = arguments}};
  engine.rule(Rule{
      .head = Atom{.predicate = path, .arguments = arguments},
      .body = body,
  });

  const auto destination = engine.variable();
  const std::array<Term, 2> queryArguments{Term{nodes.front()},
                                           Term{destination}};
  if constexpr (Cached) {
    benchmark::DoNotOptimize(count_results(engine, path, queryArguments));
  } else {
    engine.setTableCacheLimit(0);
  }

  std::size_t resultCount = 0;
  for (auto _ : state) {
    resultCount = count_results(engine, path, queryArguments);
    benchmark::DoNotOptimize(resultCount);
  }

  state.counters["answers"] = static_cast<double>(resultCount);
  state.SetItemsProcessed(state.iterations() *
                          static_cast<std::int64_t>(resultCount));
}

template <bool Cached> void BM_TransitiveReduction(benchmark::State &state) {
  const auto nodeCount = static_cast<std::size_t>(state.range(0));
  Engine engine;
  const auto nodes = make_constants(engine, nodeCount);
  const Predicate ordered = engine.predicate(2);
  const Predicate indirect = engine.predicate(2);
  const Predicate reduced = engine.predicate(2);

  std::size_t orderingCount = 0;
  for (std::size_t before = 0; before < nodeCount; ++before) {
    for (std::size_t after = before + 1; after < nodeCount; ++after) {
      const std::array arguments{nodes[before], nodes[after]};
      engine.insert(Fact{
          .predicate = ordered,
          .arguments = arguments,
      });
      ++orderingCount;
    }
  }

  const Term before{engine.variable()};
  const Term middle{engine.variable()};
  const Term after{engine.variable()};
  const std::array<Term, 2> candidate{before, after};
  const std::array<Term, 2> firstHalf{before, middle};
  const std::array<Term, 2> secondHalf{middle, after};
  const std::array indirectBody{
      Atom{
          .predicate = ordered,
          .arguments = firstHalf,
      },
      Atom{
          .predicate = ordered,
          .arguments = secondHalf,
      },
  };
  engine.rule(Rule{
      .head =
          Atom{
              .predicate = indirect,
              .arguments = candidate,
          },
      .body = indirectBody,
  });

  const std::array reductionBody{
      Atom{
          .predicate = ordered,
          .arguments = candidate,
      },
  };
  const std::array negativeBody{
      Atom{
          .predicate = indirect,
          .arguments = candidate,
      },
  };
  engine.rule(Rule{
      .head =
          Atom{
              .predicate = reduced,
              .arguments = candidate,
          },
      .body = reductionBody,
      .negativeBody = negativeBody,
  });

  const auto queryBefore = engine.variable();
  const auto queryAfter = engine.variable();
  const std::array<Term, 2> queryArguments{Term{queryBefore}, Term{queryAfter}};
  if constexpr (Cached) {
    benchmark::DoNotOptimize(count_results(engine, reduced, queryArguments));
  } else {
    engine.setTableCacheLimit(0);
  }

  std::size_t reducedCount = 0;
  for (auto _ : state) {
    reducedCount = count_results(engine, reduced, queryArguments);
    benchmark::DoNotOptimize(reducedCount);
  }

  state.counters["orderings"] = static_cast<double>(orderingCount);
  state.counters["redundant"] =
      static_cast<double>(orderingCount - reducedCount);
  state.counters["reduced"] = static_cast<double>(reducedCount);
  state.SetItemsProcessed(state.iterations() *
                          static_cast<std::int64_t>(orderingCount));
}

void BM_MonotonicUpdateAndQuery(benchmark::State &state) {
  const auto initialNodeCount = static_cast<std::size_t>(state.range(0));

  for (auto _ : state) {
    state.PauseTiming();
    auto engine = std::make_unique<Engine<>>();
    const auto nodes = make_constants(*engine, initialNodeCount + 1);
    const Predicate edge = engine->predicate(2);
    const Predicate path = engine->predicate(2);
    add_chain(*engine, edge, nodes, initialNodeCount - 1);
    add_transitive_closure_rules(*engine, edge, path);
    const std::array warmArguments{nodes.front(), nodes[initialNodeCount - 1]};
    benchmark::DoNotOptimize(engine->contains(Fact{
        .predicate = path,
        .arguments = warmArguments,
    }));
    state.ResumeTiming();

    const std::array newEdge{nodes[initialNodeCount - 1],
                             nodes[initialNodeCount]};
    engine->insert(Fact{
        .predicate = edge,
        .arguments = newEdge,
    });
    const std::array queryArguments{nodes.front(), nodes.back()};
    bool result = engine->contains(Fact{
        .predicate = path,
        .arguments = queryArguments,
    });
    benchmark::DoNotOptimize(result);

    state.PauseTiming();
    engine.reset();
    state.ResumeTiming();
  }

  state.SetItemsProcessed(state.iterations());
}

void fact_counts(benchmark::internal::Benchmark *benchmark) {
  for (int count : {16, 64, 256, 1024}) {
    benchmark->Arg(count);
  }
}

void operation_counts(benchmark::internal::Benchmark *benchmark) {
  for (int count : {16, 64, 256}) {
    benchmark->Arg(count);
  }
}

void closure_sizes(benchmark::internal::Benchmark *benchmark) {
  for (int count : {8, 16, 32, 64}) {
    benchmark->Arg(count);
  }
}

BENCHMARK_TEMPLATE(BM_AssertedFactLookup, false)
    ->Apply(fact_counts)
    ->ArgName("facts");
BENCHMARK_TEMPLATE(BM_AssertedFactLookup, true)
    ->Apply(fact_counts)
    ->ArgName("facts");
BENCHMARK_TEMPLATE(BM_ConflictJoin, false)
    ->Apply(operation_counts)
    ->ArgName("operations");
BENCHMARK_TEMPLATE(BM_ConflictJoin, true)
    ->Apply(operation_counts)
    ->ArgName("operations");
BENCHMARK_TEMPLATE(BM_TransitiveClosure, false)
    ->Apply(closure_sizes)
    ->ArgName("nodes");
BENCHMARK_TEMPLATE(BM_TransitiveClosure, true)
    ->Apply(closure_sizes)
    ->ArgName("nodes");
BENCHMARK_TEMPLATE(BM_SpecializedTransitiveClosure, false)
    ->Apply(closure_sizes)
    ->ArgName("nodes");
BENCHMARK_TEMPLATE(BM_SpecializedTransitiveClosure, true)
    ->Apply(closure_sizes)
    ->ArgName("nodes");
BENCHMARK_TEMPLATE(BM_TransitiveReduction, false)
    ->Apply(closure_sizes)
    ->ArgName("nodes");
BENCHMARK_TEMPLATE(BM_TransitiveReduction, true)
    ->Apply(closure_sizes)
    ->ArgName("nodes");
BENCHMARK(BM_MonotonicUpdateAndQuery)
    ->Apply(closure_sizes)
    ->ArgName("initial_nodes");

} // namespace

BENCHMARK_MAIN();
