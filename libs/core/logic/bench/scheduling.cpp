#include "strobe/core/logic/engine.hpp"

#include <benchmark/benchmark.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>

namespace {

using strobe::logic::Atom;
using strobe::logic::Constant;
using strobe::logic::Engine;
using strobe::logic::Fact;
using strobe::logic::Predicate;
using strobe::logic::Rule;
using strobe::logic::Term;

template <std::size_t Arity, std::size_t BodySize>
void add_rule(Engine<> &engine, Predicate head,
              const std::array<Term, Arity> &headArguments,
              const std::array<Atom, BodySize> &body) {
  engine.rule(Rule{
      .head = Atom{.predicate = head, .arguments = headArguments},
      .body = body,
  });
}

template <std::size_t Arity, std::size_t BodySize, std::size_t NegativeSize>
void add_rule(Engine<> &engine, Predicate head,
              const std::array<Term, Arity> &headArguments,
              const std::array<Atom, BodySize> &body,
              const std::array<Atom, NegativeSize> &negativeBody) {
  engine.rule(Rule{
      .head = Atom{.predicate = head, .arguments = headArguments},
      .body = body,
      .negativeBody = negativeBody,
  });
}

enum class ProgramOrderClosure {
  Nonlinear,
  LinearNext,
};

struct SchedulingModel {
  explicit SchedulingModel(
      std::size_t chainCount, bool selectiveJoinOrder,
      bool connectedChains = false,
      ProgramOrderClosure programOrderClosure = ProgramOrderClosure::Nonlinear,
      bool specializedRelations = false)
      : next(engine.predicate(2)), accesses(engine.predicate(3)),
        taskEntryBefore(engine.predicate(2)),
        taskEntryAfter(engine.predicate(2)),
        programOrder(specializedRelations ? engine.partial_order()
                                          : engine.predicate(2)),
        taskEntry(engine.predicate(2)), taskEntryAt(engine.predicate(1)),
        taskEntryBeforeAt(engine.predicate(1)),
        taskEntryBetween(specializedRelations ? engine.interval_intersects(
                                                    programOrder, taskEntryAt)
                                              : engine.predicate(2)),
        taskEntryContains(engine.predicate(2)),
        taskEntryAccesses(engine.predicate(3)),
        taskEntryProgramOrder(specializedRelations ? engine.partial_order()
                                                   : engine.predicate(2)),
        taskEntrySequencedBefore(specializedRelations ? engine.partial_order()
                                                      : engine.predicate(2)),
        taskEntrySequencedBetween(engine.predicate(2)),
        taskEntryImmediatelySequencedBefore(
            specializedRelations ? engine.cover(taskEntrySequencedBefore)
                                 : engine.predicate(2)),
        taskEntryUnequal(engine.predicate(2)),
        otherSuccessor(engine.predicate(2)),
        otherPredecessor(engine.predicate(2)),
        taskEntryUniquelySequencedBefore(
            specializedRelations ? engine.unique_cover(taskEntrySequencedBefore,
                                                       taskEntryProgramOrder)
                                 : engine.predicate(2)),
        read(engine.constant()), write(engine.constant()),
        location(engine.constant()) {
    define_rules(selectiveJoinOrder, programOrderClosure, specializedRelations);
    insert_chains(chainCount, connectedChains);
  }

  Engine<> engine;
  Predicate next;
  Predicate accesses;
  Predicate taskEntryBefore;
  Predicate taskEntryAfter;
  Predicate programOrder;
  Predicate taskEntry;
  Predicate taskEntryAt;
  Predicate taskEntryBeforeAt;
  Predicate taskEntryBetween;
  Predicate taskEntryContains;
  Predicate taskEntryAccesses;
  Predicate taskEntryProgramOrder;
  Predicate taskEntrySequencedBefore;
  Predicate taskEntrySequencedBetween;
  Predicate taskEntryImmediatelySequencedBefore;
  Predicate taskEntryUnequal;
  Predicate otherSuccessor;
  Predicate otherPredecessor;
  Predicate taskEntryUniquelySequencedBefore;
  Constant read;
  Constant write;
  Constant location;

private:
  void define_rules(bool selectiveJoinOrder,
                    ProgramOrderClosure programOrderClosure,
                    bool specializedRelations) {
    {
      const Term a{engine.variable()};
      const Term b{engine.variable()};
      const std::array<Term, 2> pair{a, b};
      const std::array body{Atom{.predicate = next, .arguments = pair}};
      add_rule(engine, programOrder, pair, body);
    }
    if (!specializedRelations) {
      const Term a{engine.variable()};
      const Term b{engine.variable()};
      const Term c{engine.variable()};
      const std::array<Term, 2> ab{a, b};
      const std::array<Term, 2> bc{b, c};
      const std::array<Term, 2> ac{a, c};
      if (programOrderClosure == ProgramOrderClosure::LinearNext) {
        const std::array body{
            Atom{.predicate = next, .arguments = ab},
            Atom{.predicate = programOrder, .arguments = bc},
        };
        add_rule(engine, programOrder, ac, body);
      } else {
        const std::array body{
            Atom{.predicate = programOrder, .arguments = ab},
            Atom{.predicate = programOrder, .arguments = bc},
        };
        add_rule(engine, programOrder, ac, body);
      }
    }
    {
      const Term task{engine.variable()};
      const Term operation{engine.variable()};
      const std::array<Term, 2> source{task, operation};
      const std::array<Term, 1> target{operation};
      const std::array body{
          Atom{.predicate = taskEntryBefore, .arguments = source},
      };
      add_rule(engine, taskEntryBeforeAt, target, body);
    }
    {
      const Term task{engine.variable()};
      const Term operation{engine.variable()};
      const std::array<Term, 2> pair{task, operation};
      const std::array body{
          Atom{.predicate = taskEntryBefore, .arguments = pair},
      };
      add_rule(engine, taskEntry, pair, body);
    }
    {
      const Term task{engine.variable()};
      const Term a{engine.variable()};
      const Term b{engine.variable()};
      const std::array<Term, 2> after{task, a};
      const std::array<Term, 2> adjacent{a, b};
      const std::array<Term, 2> head{task, b};
      const std::array<Term, 1> at{b};
      const std::array body{
          Atom{.predicate = taskEntryAfter, .arguments = after},
          Atom{.predicate = next, .arguments = adjacent},
      };
      const std::array negativeBody{
          Atom{.predicate = taskEntryBeforeAt, .arguments = at},
      };
      add_rule(engine, taskEntry, head, body, negativeBody);
    }
    if (!specializedRelations) {
      const Term a{engine.variable()};
      const Term b{engine.variable()};
      const Term c{engine.variable()};
      const Term task{engine.variable()};
      const std::array<Term, 2> ac{a, c};
      const std::array<Term, 2> cb{c, b};
      const std::array<Term, 2> entry{task, c};
      const std::array<Term, 2> head{a, b};
      const std::array body{
          Atom{.predicate = programOrder, .arguments = ac},
          Atom{.predicate = programOrder, .arguments = cb},
          Atom{.predicate = taskEntry, .arguments = entry},
      };
      add_rule(engine, taskEntryBetween, head, body);
    }
    {
      const Term task{engine.variable()};
      const Term operation{engine.variable()};
      const std::array<Term, 2> entry{task, operation};
      const std::array<Term, 1> head{operation};
      const std::array body{
          Atom{.predicate = taskEntry, .arguments = entry},
      };
      add_rule(engine, taskEntryAt, head, body);
    }
    {
      const Term task{engine.variable()};
      const Term begin{engine.variable()};
      const std::array<Term, 2> arguments{task, begin};
      const std::array body{
          Atom{.predicate = taskEntry, .arguments = arguments},
      };
      add_rule(engine, taskEntryContains, arguments, body);
    }
    {
      const Term task{engine.variable()};
      const Term begin{engine.variable()};
      const Term operation{engine.variable()};
      const std::array<Term, 2> entry{task, begin};
      const std::array<Term, 2> ordered{begin, operation};
      const std::array<Term, 2> head{task, operation};
      const std::array<Term, 2> between{begin, operation};
      const std::array<Term, 1> at{operation};
      const std::array body{
          Atom{.predicate = taskEntry, .arguments = entry},
          Atom{.predicate = programOrder, .arguments = ordered},
      };
      const std::array negativeBody{
          Atom{.predicate = taskEntryBetween, .arguments = between},
          Atom{.predicate = taskEntryAt, .arguments = at},
      };
      add_rule(engine, taskEntryContains, head, body, negativeBody);
    }
    {
      const Term task{engine.variable()};
      const Term access{engine.variable()};
      const Term loc{engine.variable()};
      const Term operation{engine.variable()};
      const std::array<Term, 2> contains{task, operation};
      const std::array<Term, 3> operationAccess{operation, access, loc};
      const std::array<Term, 3> head{task, access, loc};
      const std::array body{
          Atom{.predicate = taskEntryContains, .arguments = contains},
          Atom{.predicate = accesses, .arguments = operationAccess},
      };
      add_rule(engine, taskEntryAccesses, head, body);
    }
    {
      const Term a{engine.variable()};
      const Term b{engine.variable()};
      const Term entryA{engine.variable()};
      const Term entryB{engine.variable()};
      const std::array<Term, 2> firstEntry{a, entryA};
      const std::array<Term, 2> secondEntry{b, entryB};
      const std::array<Term, 2> ordered{entryA, entryB};
      const std::array<Term, 2> head{a, b};
      if (selectiveJoinOrder) {
        const std::array body{
            Atom{.predicate = taskEntry, .arguments = firstEntry},
            Atom{.predicate = programOrder, .arguments = ordered},
            Atom{.predicate = taskEntry, .arguments = secondEntry},
        };
        add_rule(engine, taskEntryProgramOrder, head, body);
      } else {
        const std::array body{
            Atom{.predicate = taskEntry, .arguments = firstEntry},
            Atom{.predicate = taskEntry, .arguments = secondEntry},
            Atom{.predicate = programOrder, .arguments = ordered},
        };
        add_rule(engine, taskEntryProgramOrder, head, body);
      }
    }
    if (!specializedRelations) {
      const Term a{engine.variable()};
      const Term b{engine.variable()};
      const Term c{engine.variable()};
      const std::array<Term, 2> ab{a, b};
      const std::array<Term, 2> bc{b, c};
      const std::array<Term, 2> ac{a, c};
      const std::array body{
          Atom{.predicate = taskEntryProgramOrder, .arguments = ab},
          Atom{.predicate = taskEntryProgramOrder, .arguments = bc},
      };
      add_rule(engine, taskEntryProgramOrder, ac, body);
    }
    add_sequenced_before_rule(read, write);
    add_sequenced_before_rule(write, write);
    add_sequenced_before_rule(write, read);
    if (!specializedRelations) {
      const Term a{engine.variable()};
      const Term b{engine.variable()};
      const Term c{engine.variable()};
      const std::array<Term, 2> ab{a, b};
      const std::array<Term, 2> bc{b, c};
      const std::array<Term, 2> ac{a, c};
      const std::array body{
          Atom{.predicate = taskEntrySequencedBefore, .arguments = ab},
          Atom{.predicate = taskEntrySequencedBefore, .arguments = bc},
      };
      add_rule(engine, taskEntrySequencedBefore, ac, body);
    }
    if (!specializedRelations) {
      const Term a{engine.variable()};
      const Term b{engine.variable()};
      const Term c{engine.variable()};
      const std::array<Term, 2> ac{a, c};
      const std::array<Term, 2> cb{c, b};
      const std::array<Term, 2> head{a, b};
      const std::array body{
          Atom{.predicate = taskEntrySequencedBefore, .arguments = ac},
          Atom{.predicate = taskEntrySequencedBefore, .arguments = cb},
      };
      add_rule(engine, taskEntrySequencedBetween, head, body);
    }
    if (!specializedRelations) {
      const Term a{engine.variable()};
      const Term b{engine.variable()};
      const std::array<Term, 2> arguments{a, b};
      const std::array body{
          Atom{.predicate = taskEntrySequencedBefore, .arguments = arguments},
      };
      const std::array negativeBody{
          Atom{.predicate = taskEntrySequencedBetween, .arguments = arguments},
      };
      add_rule(engine, taskEntryImmediatelySequencedBefore, arguments, body,
               negativeBody);
    }
    if (!specializedRelations) {
      const Term a{engine.variable()};
      const Term b{engine.variable()};
      const std::array<Term, 2> ab{a, b};
      const std::array body{
          Atom{.predicate = taskEntryProgramOrder, .arguments = ab},
      };
      add_rule(engine, taskEntryUnequal, ab, body);
    }
    if (!specializedRelations) {
      const Term a{engine.variable()};
      const Term b{engine.variable()};
      const std::array<Term, 2> ab{a, b};
      const std::array<Term, 2> ba{b, a};
      const std::array body{
          Atom{.predicate = taskEntryProgramOrder, .arguments = ba},
      };
      add_rule(engine, taskEntryUnequal, ab, body);
    }
    if (!specializedRelations) {
      const Term a{engine.variable()};
      const Term b{engine.variable()};
      const Term c{engine.variable()};
      const std::array<Term, 2> ac{a, c};
      const std::array<Term, 2> bc{b, c};
      const std::array<Term, 2> ab{a, b};
      const std::array body{
          Atom{.predicate = taskEntryImmediatelySequencedBefore,
               .arguments = ac},
          Atom{.predicate = taskEntryUnequal, .arguments = bc},
      };
      add_rule(engine, otherSuccessor, ab, body);
    }
    if (!specializedRelations) {
      const Term a{engine.variable()};
      const Term b{engine.variable()};
      const Term c{engine.variable()};
      const std::array<Term, 2> cb{c, b};
      const std::array<Term, 2> ac{a, c};
      const std::array<Term, 2> ab{a, b};
      const std::array body{
          Atom{.predicate = taskEntryImmediatelySequencedBefore,
               .arguments = cb},
          Atom{.predicate = taskEntryUnequal, .arguments = ac},
      };
      add_rule(engine, otherPredecessor, ab, body);
    }
    if (!specializedRelations) {
      const Term a{engine.variable()};
      const Term b{engine.variable()};
      const std::array<Term, 2> ab{a, b};
      const std::array body{
          Atom{.predicate = taskEntryImmediatelySequencedBefore,
               .arguments = ab},
      };
      const std::array negativeBody{
          Atom{.predicate = otherSuccessor, .arguments = ab},
          Atom{.predicate = otherPredecessor, .arguments = ab},
      };
      add_rule(engine, taskEntryUniquelySequencedBefore, ab, body,
               negativeBody);
    }
  }

  void add_sequenced_before_rule(Constant firstAccess, Constant secondAccess) {
    const Term a{engine.variable()};
    const Term b{engine.variable()};
    const Term loc{engine.variable()};
    const std::array<Term, 2> ordered{a, b};
    const std::array<Term, 3> first{a, Term{firstAccess}, loc};
    const std::array<Term, 3> second{b, Term{secondAccess}, loc};
    const std::array body{
        Atom{.predicate = taskEntryProgramOrder, .arguments = ordered},
        Atom{.predicate = taskEntryAccesses, .arguments = first},
        Atom{.predicate = taskEntryAccesses, .arguments = second},
    };
    add_rule(engine, taskEntrySequencedBefore, ordered, body);
  }

  void insert_chains(std::size_t chainCount, bool connectedChains) {
    std::optional<Constant> previousBaz;
    for (std::size_t index = 0; index < chainCount; ++index) {
      const Constant task1 = engine.constant();
      const Constant task2 = engine.constant();
      const Constant task3 = engine.constant();
      const Constant task4 = engine.constant();
      const Constant foo = engine.constant();
      const Constant bar = engine.constant();
      const Constant zar = engine.constant();
      const Constant baz = engine.constant();

      if (connectedChains && previousBaz.has_value()) {
        engine.insert(Fact{
            .predicate = next,
            .arguments = std::array{*previousBaz, foo},
        });
      }
      engine.insert(Fact{.predicate = accesses,
                         .arguments = std::array{foo, write, location}});
      engine.insert(Fact{.predicate = taskEntryBefore,
                         .arguments = std::array{task1, foo}});
      engine.insert(Fact{.predicate = next, .arguments = std::array{foo, bar}});
      engine.insert(Fact{.predicate = accesses,
                         .arguments = std::array{bar, read, location}});
      engine.insert(Fact{.predicate = taskEntryAfter,
                         .arguments = std::array{task2, bar}});
      engine.insert(Fact{.predicate = next, .arguments = std::array{bar, zar}});
      engine.insert(Fact{.predicate = accesses,
                         .arguments = std::array{zar, write, location}});
      engine.insert(Fact{.predicate = taskEntryBefore,
                         .arguments = std::array{task3, zar}});
      engine.insert(Fact{.predicate = next, .arguments = std::array{zar, baz}});
      engine.insert(Fact{.predicate = accesses,
                         .arguments = std::array{baz, read, location}});
      engine.insert(Fact{.predicate = taskEntryAfter,
                         .arguments = std::array{task4, baz}});
      previousBaz = baz;
    }
  }
};

enum class Target {
  ProgramOrder,
  EntryBetween,
  EntryContains,
  EntryProgramOrder,
  SequencedBefore,
  ImmediateSequencedBefore,
  UniqueSequencedBefore,
};

enum class CacheState {
  Fresh,
  Warm,
  Disabled,
};

Predicate target_predicate(const SchedulingModel &model, Target target) {
  switch (target) {
  case Target::ProgramOrder:
    return model.programOrder;
  case Target::EntryBetween:
    return model.taskEntryBetween;
  case Target::EntryContains:
    return model.taskEntryContains;
  case Target::EntryProgramOrder:
    return model.taskEntryProgramOrder;
  case Target::SequencedBefore:
    return model.taskEntrySequencedBefore;
  case Target::ImmediateSequencedBefore:
    return model.taskEntryImmediatelySequencedBefore;
  case Target::UniqueSequencedBefore:
    return model.taskEntryUniquelySequencedBefore;
  }
  return model.taskEntryUniquelySequencedBefore;
}

std::size_t count_binary_relation(SchedulingModel &model, Predicate predicate,
                                  const std::array<Term, 2> &arguments) {
  std::size_t count = 0;
  for ([[maybe_unused]] const auto substitution : model.engine.query(Atom{
           .predicate = predicate,
           .arguments = arguments,
       })) {
    ++count;
  }
  return count;
}

template <Target TargetRelation, CacheState Cache, bool SelectiveJoinOrder,
          bool ConnectedChains = false,
          ProgramOrderClosure Closure = ProgramOrderClosure::Nonlinear,
          bool SpecializedRelations = false>
void run_scheduling_benchmark(benchmark::State &state) {
  const auto chainCount = static_cast<std::size_t>(state.range(0));
  auto model = std::make_unique<SchedulingModel>(chainCount, SelectiveJoinOrder,
                                                 ConnectedChains, Closure,
                                                 SpecializedRelations);
  const Predicate predicate = target_predicate(*model, TargetRelation);
  const auto first = model->engine.variable();
  const auto second = model->engine.variable();
  const std::array<Term, 2> arguments{Term{first}, Term{second}};

  if constexpr (Cache == CacheState::Warm) {
    model->engine.setTableCacheLimit(std::numeric_limits<std::size_t>::max());
    benchmark::DoNotOptimize(
        count_binary_relation(*model, predicate, arguments));
  } else if constexpr (Cache == CacheState::Disabled) {
    model->engine.setTableCacheLimit(0);
  }

  std::size_t resultCount = 0;
  for (auto _ : state) {
    resultCount = count_binary_relation(*model, predicate, arguments);
    benchmark::DoNotOptimize(resultCount);
  }

  state.counters["answers"] = static_cast<double>(resultCount);
  state.counters["cache_kib"] =
      static_cast<double>(model->engine.tableCacheUsage()) / 1024.0;
  state.counters["tables"] =
      static_cast<double>(model->engine.tableCacheSize());
  state.SetItemsProcessed(state.iterations() *
                          static_cast<std::int64_t>(resultCount));
}

void BM_EntryProgramOrder_Current_Fresh(benchmark::State &state) {
  run_scheduling_benchmark<Target::EntryProgramOrder, CacheState::Fresh, false>(
      state);
}

void BM_SequencedBefore_Current_Fresh(benchmark::State &state) {
  run_scheduling_benchmark<Target::SequencedBefore, CacheState::Fresh, false>(
      state);
}

void BM_ImmediateSequencedBefore_Current_Fresh(benchmark::State &state) {
  run_scheduling_benchmark<Target::ImmediateSequencedBefore, CacheState::Fresh,
                           false>(state);
}

void BM_UniqueSequencedBefore_Current_Fresh(benchmark::State &state) {
  run_scheduling_benchmark<Target::UniqueSequencedBefore, CacheState::Fresh,
                           false>(state);
}

void BM_UniqueSequencedBefore_Current_Warm(benchmark::State &state) {
  run_scheduling_benchmark<Target::UniqueSequencedBefore, CacheState::Warm,
                           false>(state);
}

void BM_UniqueSequencedBefore_Current_NoCache(benchmark::State &state) {
  run_scheduling_benchmark<Target::UniqueSequencedBefore, CacheState::Disabled,
                           false>(state);
}

void BM_UniqueSequencedBefore_SelectiveJoin_Fresh(benchmark::State &state) {
  run_scheduling_benchmark<Target::UniqueSequencedBefore, CacheState::Fresh,
                           true>(state);
}

void BM_UniqueSequencedBefore_Connected_Fresh(benchmark::State &state) {
  run_scheduling_benchmark<Target::UniqueSequencedBefore, CacheState::Fresh,
                           false, true>(state);
}

void BM_UniqueSequencedBefore_Connected_Warm(benchmark::State &state) {
  run_scheduling_benchmark<Target::UniqueSequencedBefore, CacheState::Warm,
                           false, true>(state);
}

void BM_ProgramOrder_Connected_Fresh(benchmark::State &state) {
  run_scheduling_benchmark<Target::ProgramOrder, CacheState::Fresh, false,
                           true>(state);
}

void BM_EntryProgramOrder_Connected_Fresh(benchmark::State &state) {
  run_scheduling_benchmark<Target::EntryProgramOrder, CacheState::Fresh, false,
                           true>(state);
}

void BM_EntryBetween_Connected_Fresh(benchmark::State &state) {
  run_scheduling_benchmark<Target::EntryBetween, CacheState::Fresh, false,
                           true>(state);
}

void BM_EntryContains_Connected_Fresh(benchmark::State &state) {
  run_scheduling_benchmark<Target::EntryContains, CacheState::Fresh, false,
                           true>(state);
}

void BM_SequencedBefore_Connected_Fresh(benchmark::State &state) {
  run_scheduling_benchmark<Target::SequencedBefore, CacheState::Fresh, false,
                           true>(state);
}

void BM_ImmediateSequencedBefore_Connected_Fresh(benchmark::State &state) {
  run_scheduling_benchmark<Target::ImmediateSequencedBefore, CacheState::Fresh,
                           false, true>(state);
}

void BM_UniqueSequencedBefore_ConnectedLinearClosure_Fresh(
    benchmark::State &state) {
  run_scheduling_benchmark<Target::UniqueSequencedBefore, CacheState::Fresh,
                           false, true, ProgramOrderClosure::LinearNext>(state);
}

void BM_UniqueSequencedBefore_ConnectedLinearClosure_Warm(
    benchmark::State &state) {
  run_scheduling_benchmark<Target::UniqueSequencedBefore, CacheState::Warm,
                           false, true, ProgramOrderClosure::LinearNext>(state);
}

void BM_ProgramOrder_ConnectedLinearClosure_Fresh(benchmark::State &state) {
  run_scheduling_benchmark<Target::ProgramOrder, CacheState::Fresh, false, true,
                           ProgramOrderClosure::LinearNext>(state);
}

void BM_EntryBetween_ConnectedLinearClosure_Fresh(benchmark::State &state) {
  run_scheduling_benchmark<Target::EntryBetween, CacheState::Fresh, false, true,
                           ProgramOrderClosure::LinearNext>(state);
}

void BM_ImmediateSequencedBefore_ConnectedLinearClosure_Fresh(
    benchmark::State &state) {
  run_scheduling_benchmark<Target::ImmediateSequencedBefore, CacheState::Fresh,
                           false, true, ProgramOrderClosure::LinearNext>(state);
}

void BM_ProgramOrder_ConnectedSpecialized_Fresh(benchmark::State &state) {
  run_scheduling_benchmark<Target::ProgramOrder, CacheState::Fresh, false, true,
                           ProgramOrderClosure::LinearNext, true>(state);
}

void BM_EntryBetween_ConnectedSpecialized_Fresh(benchmark::State &state) {
  run_scheduling_benchmark<Target::EntryBetween, CacheState::Fresh, false, true,
                           ProgramOrderClosure::LinearNext, true>(state);
}

void BM_ImmediateSequencedBefore_ConnectedSpecialized_Fresh(
    benchmark::State &state) {
  run_scheduling_benchmark<Target::ImmediateSequencedBefore, CacheState::Fresh,
                           false, true, ProgramOrderClosure::LinearNext, true>(
      state);
}

void BM_UniqueSequencedBefore_ConnectedSpecialized_Fresh(
    benchmark::State &state) {
  run_scheduling_benchmark<Target::UniqueSequencedBefore, CacheState::Fresh,
                           false, true, ProgramOrderClosure::LinearNext, true>(
      state);
}

void BM_UniqueSequencedBefore_ConnectedSpecialized_Warm(
    benchmark::State &state) {
  run_scheduling_benchmark<Target::UniqueSequencedBefore, CacheState::Warm,
                           false, true, ProgramOrderClosure::LinearNext, true>(
      state);
}

void BM_UniqueSequencedBefore_ConnectedLinearClosure_Large_Fresh(
    benchmark::State &state) {
  run_scheduling_benchmark<Target::UniqueSequencedBefore, CacheState::Fresh,
                           false, true, ProgramOrderClosure::LinearNext>(state);
}

void BM_UniqueSequencedBefore_ConnectedSpecialized_Large_Fresh(
    benchmark::State &state) {
  run_scheduling_benchmark<Target::UniqueSequencedBefore, CacheState::Fresh,
                           false, true, ProgramOrderClosure::LinearNext, true>(
      state);
}

template <Target TargetRelation>
void BM_ConnectedSpecialized_Large_Fresh(benchmark::State &state) {
  run_scheduling_benchmark<TargetRelation, CacheState::Fresh, false, true,
                           ProgramOrderClosure::LinearNext, true>(state);
}

void chain_counts(benchmark::internal::Benchmark *benchmark) {
  for (int count : {10, 25, 50, 100}) {
    benchmark->Arg(count);
  }
}

void large_chain_counts(benchmark::internal::Benchmark *benchmark) {
  for (int count : {250, 500, 1000}) {
    benchmark->Arg(count);
  }
}

BENCHMARK(BM_EntryProgramOrder_Current_Fresh)
    ->Apply(chain_counts)
    ->ArgName("chains")
    ->Iterations(1);
BENCHMARK(BM_SequencedBefore_Current_Fresh)
    ->Apply(chain_counts)
    ->ArgName("chains")
    ->Iterations(1);
BENCHMARK(BM_ImmediateSequencedBefore_Current_Fresh)
    ->Apply(chain_counts)
    ->ArgName("chains")
    ->Iterations(1);
BENCHMARK(BM_UniqueSequencedBefore_Current_Fresh)
    ->Apply(chain_counts)
    ->ArgName("chains")
    ->Iterations(1);
BENCHMARK(BM_UniqueSequencedBefore_Current_Warm)
    ->Apply(chain_counts)
    ->ArgName("chains");
BENCHMARK(BM_UniqueSequencedBefore_SelectiveJoin_Fresh)
    ->Apply(chain_counts)
    ->ArgName("chains")
    ->Iterations(1);
BENCHMARK(BM_UniqueSequencedBefore_Connected_Fresh)
    ->Apply(chain_counts)
    ->ArgName("chains")
    ->Iterations(1);
BENCHMARK(BM_UniqueSequencedBefore_Connected_Warm)
    ->Apply(chain_counts)
    ->ArgName("chains");
BENCHMARK(BM_ProgramOrder_Connected_Fresh)
    ->Apply(chain_counts)
    ->ArgName("chains")
    ->Iterations(1);
BENCHMARK(BM_EntryProgramOrder_Connected_Fresh)
    ->Apply(chain_counts)
    ->ArgName("chains")
    ->Iterations(1);
BENCHMARK(BM_EntryBetween_Connected_Fresh)
    ->Apply(chain_counts)
    ->ArgName("chains")
    ->Iterations(1);
BENCHMARK(BM_EntryContains_Connected_Fresh)
    ->Apply(chain_counts)
    ->ArgName("chains")
    ->Iterations(1);
BENCHMARK(BM_SequencedBefore_Connected_Fresh)
    ->Apply(chain_counts)
    ->ArgName("chains")
    ->Iterations(1);
BENCHMARK(BM_ImmediateSequencedBefore_Connected_Fresh)
    ->Apply(chain_counts)
    ->ArgName("chains")
    ->Iterations(1);
BENCHMARK(BM_UniqueSequencedBefore_ConnectedLinearClosure_Fresh)
    ->Apply(chain_counts)
    ->ArgName("chains")
    ->Iterations(1);
BENCHMARK(BM_UniqueSequencedBefore_ConnectedLinearClosure_Warm)
    ->Apply(chain_counts)
    ->ArgName("chains");
BENCHMARK(BM_ProgramOrder_ConnectedLinearClosure_Fresh)
    ->Apply(chain_counts)
    ->ArgName("chains")
    ->Iterations(1);
BENCHMARK(BM_EntryBetween_ConnectedLinearClosure_Fresh)
    ->Apply(chain_counts)
    ->ArgName("chains")
    ->Iterations(1);
BENCHMARK(BM_ImmediateSequencedBefore_ConnectedLinearClosure_Fresh)
    ->Apply(chain_counts)
    ->ArgName("chains")
    ->Iterations(1);
BENCHMARK(BM_ProgramOrder_ConnectedSpecialized_Fresh)
    ->Apply(chain_counts)
    ->ArgName("chains")
    ->Iterations(1);
BENCHMARK(BM_EntryBetween_ConnectedSpecialized_Fresh)
    ->Apply(chain_counts)
    ->ArgName("chains")
    ->Iterations(1);
BENCHMARK(BM_ImmediateSequencedBefore_ConnectedSpecialized_Fresh)
    ->Apply(chain_counts)
    ->ArgName("chains")
    ->Iterations(1);
BENCHMARK(BM_UniqueSequencedBefore_ConnectedSpecialized_Fresh)
    ->Apply(chain_counts)
    ->ArgName("chains")
    ->Iterations(1);
BENCHMARK(BM_UniqueSequencedBefore_ConnectedSpecialized_Warm)
    ->Apply(chain_counts)
    ->ArgName("chains");
BENCHMARK(BM_UniqueSequencedBefore_ConnectedLinearClosure_Large_Fresh)
    ->Apply(large_chain_counts)
    ->ArgName("chains")
    ->Iterations(1);
BENCHMARK(BM_UniqueSequencedBefore_ConnectedSpecialized_Large_Fresh)
    ->Apply(large_chain_counts)
    ->ArgName("chains")
    ->Iterations(1);
BENCHMARK_TEMPLATE(BM_ConnectedSpecialized_Large_Fresh, Target::ProgramOrder)
    ->Arg(1000)
    ->ArgName("chains")
    ->Iterations(1);
BENCHMARK_TEMPLATE(BM_ConnectedSpecialized_Large_Fresh, Target::EntryContains)
    ->Arg(1000)
    ->ArgName("chains")
    ->Iterations(1);
BENCHMARK_TEMPLATE(BM_ConnectedSpecialized_Large_Fresh,
                   Target::EntryProgramOrder)
    ->Arg(1000)
    ->ArgName("chains")
    ->Iterations(1);
BENCHMARK_TEMPLATE(BM_ConnectedSpecialized_Large_Fresh, Target::SequencedBefore)
    ->Arg(1000)
    ->ArgName("chains")
    ->Iterations(1);
BENCHMARK_TEMPLATE(BM_ConnectedSpecialized_Large_Fresh,
                   Target::ImmediateSequencedBefore)
    ->Arg(1000)
    ->ArgName("chains")
    ->Iterations(1);

BENCHMARK(BM_UniqueSequencedBefore_Current_NoCache)
    ->Arg(10)
    ->Arg(25)
    ->ArgName("chains")
    ->Iterations(1);

} // namespace

BENCHMARK_MAIN();
