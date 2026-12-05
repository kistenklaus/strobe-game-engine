#include "strobe/core/logic/engine.hpp"

#include <algorithm>
#include <array>
#include <gtest/gtest.h>
#include <utility>
#include <vector>

namespace {

using strobe::logic::Atom;
using strobe::logic::Constant;
using strobe::logic::Engine;
using strobe::logic::Fact;
using strobe::logic::Rule;
using strobe::logic::Substitution;
using strobe::logic::Term;

TEST(LogicEngine, FindsInsertedFacts) {
  Engine engine;
  const Constant alex = engine.constant();
  const Constant bob = engine.constant();
  const Constant mary = engine.constant();
  const auto parent = engine.predicate(2);

  const std::array insertedArguments{alex, bob};
  engine.insert(Fact{
      .predicate = parent,
      .arguments = insertedArguments,
  });

  const std::array missingArguments{alex, mary};
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = parent,
      .arguments = insertedArguments,
  }));
  EXPECT_FALSE(engine.contains(Fact{
      .predicate = parent,
      .arguments = missingArguments,
  }));
}

TEST(LogicEngine, IgnoresDuplicateFacts) {
  Engine engine;
  const Constant alex = engine.constant();
  const Constant bob = engine.constant();
  const auto parent = engine.predicate(2);
  const std::array arguments{alex, bob};
  const Fact fact{
      .predicate = parent,
      .arguments = arguments,
  };

  engine.insert(fact);
  engine.insert(fact);

  EXPECT_TRUE(engine.contains(fact));
}

TEST(LogicEngine, AppliesNonRecursiveRule) {
  Engine engine;
  const Constant alex = engine.constant();
  const Constant bob = engine.constant();
  const Constant mary = engine.constant();
  const auto parent = engine.predicate(2);
  const auto respects = engine.predicate(2);

  const std::array parentArguments{alex, bob};
  engine.insert(Fact{
      .predicate = parent,
      .arguments = parentArguments,
  });

  const Term x{engine.variable()};
  const Term y{engine.variable()};
  const std::array<Term, 2> variables{x, y};
  const std::array body{
      Atom{
          .predicate = parent,
          .arguments = variables,
      },
  };
  engine.rule(Rule{
      .head =
          Atom{
              .predicate = respects,
              .arguments = variables,
          },
      .body = body,
  });

  const std::array derivedArguments{alex, bob};
  const std::array missingArguments{alex, mary};
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = respects,
      .arguments = derivedArguments,
  }));
  EXPECT_FALSE(engine.contains(Fact{
      .predicate = respects,
      .arguments = missingArguments,
  }));
}

TEST(LogicEngine, JoinsMultipleNonRecursiveGoals) {
  Engine engine;
  const Constant alex = engine.constant();
  const Constant bob = engine.constant();
  const Constant mary = engine.constant();
  const auto parent = engine.predicate(2);
  const auto grandparent = engine.predicate(2);

  const std::array firstParent{alex, bob};
  const std::array secondParent{bob, mary};
  engine.insert(Fact{
      .predicate = parent,
      .arguments = firstParent,
  });
  engine.insert(Fact{
      .predicate = parent,
      .arguments = secondParent,
  });

  const Term x{engine.variable()};
  const Term y{engine.variable()};
  const Term z{engine.variable()};
  const std::array<Term, 2> xy{x, y};
  const std::array<Term, 2> yz{y, z};
  const std::array<Term, 2> xz{x, z};
  const std::array body{
      Atom{
          .predicate = parent,
          .arguments = xy,
      },
      Atom{
          .predicate = parent,
          .arguments = yz,
      },
  };
  engine.rule(Rule{
      .head =
          Atom{
              .predicate = grandparent,
              .arguments = xz,
          },
      .body = body,
  });

  const std::array derivedArguments{alex, mary};
  const std::array missingArguments{mary, alex};
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = grandparent,
      .arguments = derivedArguments,
  }));
  EXPECT_FALSE(engine.contains(Fact{
      .predicate = grandparent,
      .arguments = missingArguments,
  }));
}

TEST(LogicEngine, QueryEnumeratesSubstitutionsForDistinctVariables) {
  Engine engine;
  const Constant alex = engine.constant();
  const Constant bob = engine.constant();
  const Constant mary = engine.constant();
  const auto parent = engine.predicate(2);

  const std::array firstParent{alex, bob};
  const std::array secondParent{bob, mary};
  engine.insert(Fact{
      .predicate = parent,
      .arguments = firstParent,
  });
  engine.insert(Fact{
      .predicate = parent,
      .arguments = secondParent,
  });

  const auto x = engine.variable();
  const auto y = engine.variable();
  std::vector<std::pair<Constant, Constant>> answers;

  for (const Substitution substitution : engine.query(Atom{
           .predicate = parent,
           .arguments = std::array<Term, 2>{Term{x}, Term{y}},
       })) {
    ASSERT_EQ(substitution.variables.size(), 2);
    ASSERT_EQ(substitution.arguments.size(), 2);
    EXPECT_EQ(substitution.variables[0], x);
    EXPECT_EQ(substitution.variables[1], y);
    answers.emplace_back(substitution.arguments[0], substitution.arguments[1]);
  }

  EXPECT_EQ(answers.size(), 2);
  EXPECT_NE(std::ranges::find(answers, std::pair{alex, bob}), answers.end());
  EXPECT_NE(std::ranges::find(answers, std::pair{bob, mary}), answers.end());
}

TEST(LogicEngine, QueryFiltersConstantsAndRepeatedVariables) {
  Engine engine;
  const Constant alex = engine.constant();
  const Constant bob = engine.constant();
  const auto relation = engine.predicate(2);

  const std::array reflexive{alex, alex};
  const std::array nonReflexive{alex, bob};
  engine.insert(Fact{
      .predicate = relation,
      .arguments = reflexive,
  });
  engine.insert(Fact{
      .predicate = relation,
      .arguments = nonReflexive,
  });

  const auto x = engine.variable();
  std::vector<Constant> answers;
  for (const Substitution substitution : engine.query(Atom{
           .predicate = relation,
           .arguments = std::array<Term, 2>{Term{x}, Term{x}},
       })) {
    ASSERT_EQ(substitution.variables.size(), 1);
    ASSERT_EQ(substitution.arguments.size(), 1);
    EXPECT_EQ(substitution.variables[0], x);
    answers.push_back(substitution.arguments[0]);
  }

  ASSERT_EQ(answers.size(), 1);
  EXPECT_EQ(answers[0], alex);
}

TEST(LogicEngine, GroundQueryYieldsOneEmptySubstitutionOnSuccess) {
  Engine engine;
  const Constant alex = engine.constant();
  const Constant bob = engine.constant();
  const auto parent = engine.predicate(2);
  const std::array factArguments{alex, bob};
  engine.insert(Fact{
      .predicate = parent,
      .arguments = factArguments,
  });

  std::size_t successCount = 0;
  for (const Substitution substitution : engine.query(Atom{
           .predicate = parent,
           .arguments = std::array<Term, 2>{Term{alex}, Term{bob}},
       })) {
    EXPECT_TRUE(substitution.variables.empty());
    EXPECT_TRUE(substitution.arguments.empty());
    ++successCount;
  }
  EXPECT_EQ(successCount, 1);

  std::size_t failureCount = 0;
  for ([[maybe_unused]] const Substitution substitution : engine.query(Atom{
           .predicate = parent,
           .arguments = std::array<Term, 2>{Term{bob}, Term{alex}},
       })) {
    ++failureCount;
  }
  EXPECT_EQ(failureCount, 0);
}

TEST(LogicEngine, QuerySuppressesDuplicateDerivedSubstitutions) {
  Engine engine;
  const Constant alex = engine.constant();
  const auto source = engine.predicate(1);
  const auto derived = engine.predicate(1);
  const std::array sourceArguments{alex};
  engine.insert(Fact{
      .predicate = source,
      .arguments = sourceArguments,
  });

  const Term ruleVariable{engine.variable()};
  const std::array<Term, 1> ruleArguments{ruleVariable};
  const std::array ruleBody{
      Atom{
          .predicate = source,
          .arguments = ruleArguments,
      },
  };
  const Rule duplicateRule{
      .head =
          Atom{
              .predicate = derived,
              .arguments = ruleArguments,
          },
      .body = ruleBody,
  };
  engine.rule(duplicateRule);
  engine.rule(duplicateRule);

  const auto queryVariable = engine.variable();
  std::vector<Constant> answers;
  for (const Substitution substitution : engine.query(Atom{
           .predicate = derived,
           .arguments = std::array<Term, 1>{Term{queryVariable}},
       })) {
    ASSERT_EQ(substitution.arguments.size(), 1);
    answers.push_back(substitution.arguments[0]);
  }

  ASSERT_EQ(answers.size(), 1);
  EXPECT_EQ(answers[0], alex);
}

TEST(LogicEngine, IndexedRelationsPreserveJoinAndDeduplicationResults) {
  Engine engine;
  const Constant owner = engine.constant();
  const auto source = engine.predicate(2);
  const auto derived = engine.predicate(1);
  std::vector<Constant> values;
  values.reserve(16);
  for (std::size_t index = 0; index < 16; ++index) {
    values.push_back(engine.constant());
    const std::array arguments{owner, values.back()};
    engine.insert(Fact{.predicate = source, .arguments = arguments});
  }
  const std::array duplicateArguments{owner, values.back()};
  engine.insert(Fact{.predicate = source, .arguments = duplicateArguments});

  const Term value{engine.variable()};
  const std::array<Term, 1> headArguments{value};
  const std::array<Term, 2> bodyArguments{Term{owner}, value};
  const std::array body{
      Atom{.predicate = source, .arguments = bodyArguments},
  };
  const Rule rule{
      .head = Atom{.predicate = derived, .arguments = headArguments},
      .body = body,
  };
  engine.rule(rule);
  engine.rule(rule);

  const auto queryVariable = engine.variable();
  std::vector<Constant> answers;
  for (const Substitution substitution : engine.query(Atom{
           .predicate = derived,
           .arguments = std::array<Term, 1>{Term{queryVariable}},
       })) {
    ASSERT_EQ(substitution.arguments.size(), 1);
    answers.push_back(substitution.arguments[0]);
  }

  EXPECT_EQ(answers.size(), values.size());
  for (const Constant expected : values) {
    EXPECT_NE(std::ranges::find(answers, expected), answers.end());
  }
}

TEST(LogicEngine, CanUpdateEngineAfterAbandoningQuery) {
  Engine engine;
  const Constant alex = engine.constant();
  const Constant bob = engine.constant();
  const auto person = engine.predicate(1);
  const std::array firstPerson{alex};
  engine.insert(Fact{
      .predicate = person,
      .arguments = firstPerson,
  });

  const auto queryVariable = engine.variable();
  {
    auto results = engine.query(Atom{
        .predicate = person,
        .arguments = std::array<Term, 1>{Term{queryVariable}},
    });
    const auto first = results.begin();
    ASSERT_NE(first, results.end());
    ASSERT_EQ((*first).arguments.size(), 1);
    EXPECT_EQ((*first).arguments[0], alex);
  }

  const std::array secondPerson{bob};
  engine.insert(Fact{
      .predicate = person,
      .arguments = secondPerson,
  });

  std::vector<Constant> answers;
  for (const Substitution substitution : engine.query(Atom{
           .predicate = person,
           .arguments = std::array<Term, 1>{Term{queryVariable}},
       })) {
    answers.push_back(substitution.arguments[0]);
  }

  EXPECT_EQ(answers.size(), 2);
  EXPECT_NE(std::ranges::find(answers, alex), answers.end());
  EXPECT_NE(std::ranges::find(answers, bob), answers.end());
}

TEST(LogicEngine, TabledRecursionTerminatesOnCyclicTransitiveClosure) {
  Engine engine;
  const Constant a = engine.constant();
  const Constant b = engine.constant();
  const Constant c = engine.constant();
  const auto edge = engine.predicate(2);
  const auto path = engine.predicate(2);

  for (const std::array arguments : {
           std::array{a, b},
           std::array{b, c},
           std::array{c, a},
       }) {
    engine.insert(Fact{
        .predicate = edge,
        .arguments = arguments,
    });
  }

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

  const Term recursiveX{engine.variable()};
  const Term recursiveY{engine.variable()};
  const Term recursiveZ{engine.variable()};
  const std::array<Term, 2> xy{recursiveX, recursiveY};
  const std::array<Term, 2> yz{recursiveY, recursiveZ};
  const std::array<Term, 2> xz{recursiveX, recursiveZ};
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

  const auto destination = engine.variable();
  std::vector<Constant> answers;
  for (const Substitution substitution : engine.query(Atom{
           .predicate = path,
           .arguments = std::array<Term, 2>{Term{a}, Term{destination}},
       })) {
    ASSERT_EQ(substitution.arguments.size(), 1);
    answers.push_back(substitution.arguments[0]);
  }

  EXPECT_EQ(answers.size(), 3);
  EXPECT_NE(std::ranges::find(answers, a), answers.end());
  EXPECT_NE(std::ranges::find(answers, b), answers.end());
  EXPECT_NE(std::ranges::find(answers, c), answers.end());
}

TEST(LogicEngine, TabledEvaluationSupportsLeftRecursion) {
  Engine engine;
  const Constant a = engine.constant();
  const Constant b = engine.constant();
  const Constant c = engine.constant();
  const auto edge = engine.predicate(2);
  const auto path = engine.predicate(2);

  for (const std::array arguments : {
           std::array{a, b},
           std::array{b, c},
       }) {
    engine.insert(Fact{
        .predicate = edge,
        .arguments = arguments,
    });
  }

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

  const Term recursiveX{engine.variable()};
  const Term recursiveY{engine.variable()};
  const Term recursiveZ{engine.variable()};
  const std::array<Term, 2> xy{recursiveX, recursiveY};
  const std::array<Term, 2> yz{recursiveY, recursiveZ};
  const std::array<Term, 2> xz{recursiveX, recursiveZ};
  const std::array recursiveBody{
      Atom{
          .predicate = path,
          .arguments = xy,
      },
      Atom{
          .predicate = edge,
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

  const std::array transitivePath{a, c};
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = path,
      .arguments = transitivePath,
  }));
}

TEST(LogicEngine, MutuallyRecursiveTablesReachAFixedPoint) {
  Engine engine;
  const Constant alex = engine.constant();
  const auto seed = engine.predicate(1);
  const auto even = engine.predicate(1);
  const auto odd = engine.predicate(1);
  const std::array seedArguments{alex};
  engine.insert(Fact{
      .predicate = seed,
      .arguments = seedArguments,
  });

  const Term seedVariable{engine.variable()};
  const std::array<Term, 1> seedTerms{seedVariable};
  const std::array seedBody{
      Atom{
          .predicate = seed,
          .arguments = seedTerms,
      },
  };
  engine.rule(Rule{
      .head =
          Atom{
              .predicate = even,
              .arguments = seedTerms,
          },
      .body = seedBody,
  });

  const Term oddVariable{engine.variable()};
  const std::array<Term, 1> oddTerms{oddVariable};
  const std::array oddBody{
      Atom{
          .predicate = even,
          .arguments = oddTerms,
      },
  };
  engine.rule(Rule{
      .head =
          Atom{
              .predicate = odd,
              .arguments = oddTerms,
          },
      .body = oddBody,
  });

  const Term evenVariable{engine.variable()};
  const std::array<Term, 1> evenTerms{evenVariable};
  const std::array evenBody{
      Atom{
          .predicate = odd,
          .arguments = evenTerms,
      },
  };
  engine.rule(Rule{
      .head =
          Atom{
              .predicate = even,
              .arguments = evenTerms,
          },
      .body = evenBody,
  });

  EXPECT_TRUE(engine.contains(Fact{
      .predicate = odd,
      .arguments = seedArguments,
  }));
}

TEST(LogicEngine, ReusesTablesAndRecomputesAfterFactInsertion) {
  Engine engine;
  const Constant a = engine.constant();
  const Constant b = engine.constant();
  const Constant c = engine.constant();
  const auto edge = engine.predicate(2);
  const auto path = engine.predicate(2);

  const std::array initialEdge{a, b};
  engine.insert(Fact{
      .predicate = edge,
      .arguments = initialEdge,
  });

  const Term x{engine.variable()};
  const Term y{engine.variable()};
  const std::array<Term, 2> variables{x, y};
  const std::array body{
      Atom{
          .predicate = edge,
          .arguments = variables,
      },
  };
  engine.rule(Rule{
      .head =
          Atom{
              .predicate = path,
              .arguments = variables,
          },
      .body = body,
  });

  const std::array firstQuery{a, b};
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = path,
      .arguments = firstQuery,
  }));
  const std::size_t cachedTables = engine.tableCacheSize();
  EXPECT_GT(cachedTables, 0);

  EXPECT_TRUE(engine.contains(Fact{
      .predicate = path,
      .arguments = firstQuery,
  }));
  EXPECT_EQ(engine.tableCacheSize(), cachedTables);

  const std::array newEdge{b, c};
  engine.insert(Fact{
      .predicate = edge,
      .arguments = newEdge,
  });
  const std::array secondQuery{b, c};
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = path,
      .arguments = secondQuery,
  }));
}

TEST(LogicEngine, RecomputesCompletedTablesAfterRuleInsertion) {
  Engine engine;
  const Constant alex = engine.constant();
  const auto source = engine.predicate(1);
  const auto derived = engine.predicate(1);
  const std::array arguments{alex};
  engine.insert(Fact{
      .predicate = source,
      .arguments = arguments,
  });

  EXPECT_FALSE(engine.contains(Fact{
      .predicate = derived,
      .arguments = arguments,
  }));

  const Term x{engine.variable()};
  const std::array<Term, 1> variable{x};
  const std::array body{
      Atom{
          .predicate = source,
          .arguments = variable,
      },
  };
  engine.rule(Rule{
      .head =
          Atom{
              .predicate = derived,
              .arguments = variable,
          },
      .body = body,
  });

  EXPECT_TRUE(engine.contains(Fact{
      .predicate = derived,
      .arguments = arguments,
  }));
}

TEST(LogicEngine, StratifiedNegationExpressesTransitiveReduction) {
  Engine engine;
  const std::array nodes{
      engine.constant(),
      engine.constant(),
      engine.constant(),
      engine.constant(),
  };
  const auto ordered = engine.predicate(2);
  const auto indirect = engine.predicate(2);
  const auto reduced = engine.predicate(2);

  for (std::size_t before = 0; before < nodes.size(); ++before) {
    for (std::size_t after = before + 1; after < nodes.size(); ++after) {
      const std::array arguments{nodes[before], nodes[after]};
      engine.insert(Fact{
          .predicate = ordered,
          .arguments = arguments,
      });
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
  std::vector<std::pair<Constant, Constant>> answers;
  for (const Substitution substitution : engine.query(Atom{
           .predicate = reduced,
           .arguments =
               std::array<Term, 2>{Term{queryBefore}, Term{queryAfter}},
       })) {
    ASSERT_EQ(substitution.arguments.size(), 2);
    answers.emplace_back(substitution.arguments[0], substitution.arguments[1]);
  }

  EXPECT_EQ(answers.size(), 3);
  for (std::size_t index = 0; index + 1 < nodes.size(); ++index) {
    EXPECT_NE(
        std::ranges::find(answers, std::pair{nodes[index], nodes[index + 1]}),
        answers.end());
  }
}

TEST(LogicEngine, SpecializedPartialOrderRelationsComposeAndUpdate) {
  Engine engine;
  const std::array nodes{
      engine.constant(), engine.constant(), engine.constant(),
      engine.constant(), engine.constant(),
  };
  const auto order = engine.partial_order();
  const auto immediate = engine.cover(order);
  const auto strictlyBetween = engine.between(order);
  const auto selected = engine.predicate(1);
  const auto intersects = engine.interval_intersects(order, selected);

  for (std::size_t index = 0; index + 2 < nodes.size(); ++index) {
    const std::array edge{nodes[index], nodes[index + 1]};
    engine.insert(Fact{.predicate = order, .arguments = edge});
  }
  const std::array selectedArguments{nodes[2]};
  engine.insert(Fact{.predicate = selected, .arguments = selectedArguments});

  const std::array firstToFourth{nodes[0], nodes[3]};
  const std::array fourthToFirst{nodes[3], nodes[0]};
  EXPECT_TRUE(
      engine.contains(Fact{.predicate = order, .arguments = firstToFourth}));
  EXPECT_FALSE(
      engine.contains(Fact{.predicate = order, .arguments = fourthToFirst}));

  const std::array adjacent{nodes[1], nodes[2]};
  const std::array nonAdjacent{nodes[0], nodes[2]};
  EXPECT_TRUE(
      engine.contains(Fact{.predicate = immediate, .arguments = adjacent}));
  EXPECT_FALSE(
      engine.contains(Fact{.predicate = immediate, .arguments = nonAdjacent}));

  const std::array betweenArguments{nodes[0], nodes[2], nodes[3]};
  const std::array endpointArguments{nodes[0], nodes[3], nodes[3]};
  EXPECT_TRUE(engine.contains(
      Fact{.predicate = strictlyBetween, .arguments = betweenArguments}));
  EXPECT_FALSE(engine.contains(
      Fact{.predicate = strictlyBetween, .arguments = endpointArguments}));

  const std::array intersectedInterval{nodes[0], nodes[3]};
  const std::array endpointOnlyInterval{nodes[0], nodes[2]};
  EXPECT_TRUE(engine.contains(
      Fact{.predicate = intersects, .arguments = intersectedInterval}));
  EXPECT_FALSE(engine.contains(
      Fact{.predicate = intersects, .arguments = endpointOnlyInterval}));

  const std::array appendedEdge{nodes[3], nodes[4]};
  engine.insert(Fact{.predicate = order, .arguments = appendedEdge});
  const std::array firstToLast{nodes[0], nodes[4]};
  EXPECT_TRUE(
      engine.contains(Fact{.predicate = order, .arguments = firstToLast}));
  EXPECT_TRUE(
      engine.contains(Fact{.predicate = immediate, .arguments = appendedEdge}));
}

TEST(LogicEngine, SpecializedPartialOrderClosesRuleDerivedEdges) {
  Engine engine;
  const std::array nodes{
      engine.constant(),
      engine.constant(),
      engine.constant(),
      engine.constant(),
  };
  const auto next = engine.predicate(2);
  const auto order = engine.partial_order();
  const auto strictlyBetween = engine.between(order);

  const Term before{engine.variable()};
  const Term after{engine.variable()};
  const std::array<Term, 2> pair{before, after};
  const std::array body{Atom{.predicate = next, .arguments = pair}};
  engine.rule(Rule{
      .head = Atom{.predicate = order, .arguments = pair},
      .body = body,
  });

  for (std::size_t index = 0; index + 1 < nodes.size(); ++index) {
    const std::array edge{nodes[index], nodes[index + 1]};
    engine.insert(Fact{.predicate = next, .arguments = edge});
  }

  const std::array endpoints{nodes.front(), nodes.back()};
  const std::array betweenArguments{nodes.front(), nodes[1], nodes.back()};
  EXPECT_TRUE(
      engine.contains(Fact{.predicate = order, .arguments = endpoints}));
  EXPECT_TRUE(engine.contains(
      Fact{.predicate = strictlyBetween, .arguments = betweenArguments}));
}

TEST(LogicEngine, PartialOrderSupportsEveryBoundAccessModeInRulesAndQueries) {
  Engine engine;
  const std::array nodes{
      engine.constant(),
      engine.constant(),
      engine.constant(),
      engine.constant(),
  };
  const auto order = engine.partial_order();
  const auto node = engine.predicate(1);
  const auto afterFirst = engine.predicate(1);
  const auto beforeLast = engine.predicate(1);
  const auto copiedOrder = engine.predicate(2);
  const auto notBeforeLast = engine.predicate(1);

  for (const Constant value : nodes) {
    engine.insert(Fact{.predicate = node, .arguments = std::array{value}});
  }
  for (std::size_t index = 0; index + 1 < nodes.size(); ++index) {
    engine.insert(
        Fact{.predicate = order,
             .arguments = std::array{nodes[index], nodes[index + 1]}});
  }

  {
    const Term value{engine.variable()};
    const std::array<Term, 1> head{value};
    const std::array<Term, 2> ordered{Term{nodes.front()}, value};
    engine.rule(Rule{
        .head = Atom{.predicate = afterFirst, .arguments = head},
        .body = std::array{Atom{.predicate = order, .arguments = ordered}},
    });
  }
  {
    const Term value{engine.variable()};
    const std::array<Term, 1> head{value};
    const std::array<Term, 2> ordered{value, Term{nodes.back()}};
    engine.rule(Rule{
        .head = Atom{.predicate = beforeLast, .arguments = head},
        .body = std::array{Atom{.predicate = order, .arguments = ordered}},
    });
  }
  {
    const Term before{engine.variable()};
    const Term after{engine.variable()};
    const std::array<Term, 2> pair{before, after};
    engine.rule(Rule{
        .head = Atom{.predicate = copiedOrder, .arguments = pair},
        .body = std::array{Atom{.predicate = order, .arguments = pair}},
    });
  }
  {
    const Term value{engine.variable()};
    const std::array<Term, 1> unary{value};
    const std::array<Term, 2> ordered{value, Term{nodes.back()}};
    engine.rule(Rule{
        .head = Atom{.predicate = notBeforeLast, .arguments = unary},
        .body = std::array{Atom{.predicate = node, .arguments = unary}},
        .negativeBody =
            std::array{Atom{.predicate = order, .arguments = ordered}},
    });
  }

  for (std::size_t index = 1; index < nodes.size(); ++index) {
    EXPECT_TRUE(engine.contains(Fact{
        .predicate = afterFirst,
        .arguments = std::array{nodes[index]},
    }));
  }
  for (std::size_t index = 0; index + 1 < nodes.size(); ++index) {
    EXPECT_TRUE(engine.contains(Fact{
        .predicate = beforeLast,
        .arguments = std::array{nodes[index]},
    }));
  }
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = copiedOrder,
      .arguments = std::array{nodes.front(), nodes.back()},
  }));
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = notBeforeLast,
      .arguments = std::array{nodes.back()},
  }));
  EXPECT_FALSE(engine.contains(Fact{
      .predicate = notBeforeLast,
      .arguments = std::array{nodes.front()},
  }));

  const auto after = engine.variable();
  std::vector<Constant> afterAnswers;
  for (const Substitution substitution : engine.query(Atom{
           .predicate = order,
           .arguments = std::array<Term, 2>{Term{nodes.front()}, Term{after}},
       })) {
    afterAnswers.push_back(substitution.arguments[0]);
  }
  EXPECT_EQ(afterAnswers.size(), nodes.size() - 1);

  const auto before = engine.variable();
  std::vector<Constant> beforeAnswers;
  for (const Substitution substitution : engine.query(Atom{
           .predicate = order,
           .arguments = std::array<Term, 2>{Term{before}, Term{nodes.back()}},
       })) {
    beforeAnswers.push_back(substitution.arguments[0]);
  }
  EXPECT_EQ(beforeAnswers.size(), nodes.size() - 1);
}

TEST(LogicEngine, PartialOrderFiltersEndpointRelationsBySharedValues) {
  Engine engine;
  const std::array nodes{
      engine.constant(), engine.constant(), engine.constant(),
      engine.constant(), engine.constant(), engine.constant(),
      engine.constant(),
  };
  const Constant read = engine.constant();
  const Constant write = engine.constant();
  const Constant firstLocation = engine.constant();
  const Constant secondLocation = engine.constant();
  const auto order = engine.partial_order();
  const auto accesses = engine.predicate(3);
  const auto hazardOrder = engine.partial_order();

  for (const auto edge : {
           std::array{nodes[0], nodes[1]},
           std::array{nodes[1], nodes[2]},
           std::array{nodes[0], nodes[3]},
           std::array{nodes[3], nodes[4]},
           std::array{nodes[4], nodes[5]},
       }) {
    engine.insert(Fact{.predicate = order, .arguments = edge});
  }
  for (const auto access : {
           std::array{nodes[0], write, firstLocation},
           std::array{nodes[1], read, firstLocation},
           std::array{nodes[2], write, firstLocation},
           std::array{nodes[3], read, secondLocation},
           std::array{nodes[4], write, secondLocation},
       }) {
    engine.insert(Fact{.predicate = accesses, .arguments = access});
  }

  const auto addHazardRule = [&](Constant firstAccess, Constant secondAccess) {
    const Term before{engine.variable()};
    const Term after{engine.variable()};
    const Term location{engine.variable()};
    const std::array<Term, 2> ordered{before, after};
    const std::array<Term, 3> first{before, Term{firstAccess}, location};
    const std::array<Term, 3> second{after, Term{secondAccess}, location};
    engine.rule(Rule{
        .head = Atom{.predicate = hazardOrder, .arguments = ordered},
        .body =
            std::array{
                Atom{.predicate = order, .arguments = ordered},
                Atom{.predicate = accesses, .arguments = first},
                Atom{.predicate = accesses, .arguments = second},
            },
    });
  };
  addHazardRule(write, read);
  addHazardRule(write, write);
  addHazardRule(read, write);

  const auto countHazards = [&] {
    const Term before{engine.variable()};
    const Term after{engine.variable()};
    std::size_t count = 0;
    for ([[maybe_unused]] const Substitution substitution : engine.query(Atom{
             .predicate = hazardOrder,
             .arguments = std::array<Term, 2>{before, after},
         })) {
      ++count;
    }
    return count;
  };

  EXPECT_EQ(countHazards(), 4);
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = hazardOrder,
      .arguments = std::array{nodes[0], nodes[2]},
  }));
  EXPECT_FALSE(engine.contains(Fact{
      .predicate = hazardOrder,
      .arguments = std::array{nodes[0], nodes[3]},
  }));

  engine.insert(Fact{
      .predicate = accesses,
      .arguments = std::array{nodes[5], read, secondLocation},
  });
  EXPECT_EQ(countHazards(), 6);
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = hazardOrder,
      .arguments = std::array{nodes[3], nodes[5]},
  }));

  engine.insert(Fact{
      .predicate = accesses,
      .arguments = std::array{nodes[6], read, secondLocation},
  });
  EXPECT_EQ(countHazards(), 6);
  engine.insert(Fact{
      .predicate = order,
      .arguments = std::array{nodes[5], nodes[6]},
  });
  EXPECT_EQ(countHazards(), 8);
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = hazardOrder,
      .arguments = std::array{nodes[3], nodes[6]},
  }));

  engine.setTableCacheLimit(0);
  EXPECT_EQ(countHazards(), 8);
}

TEST(LogicEngine, PartialOrderFilterHandlesNonleadingEndpointsAndMultipleKeys) {
  Engine engine;
  const std::array nodes{
      engine.constant(),
      engine.constant(),
      engine.constant(),
      engine.constant(),
  };
  const Constant read = engine.constant();
  const Constant write = engine.constant();
  const Constant firstResource = engine.constant();
  const Constant secondResource = engine.constant();
  const Constant firstPhase = engine.constant();
  const Constant secondPhase = engine.constant();
  const auto order = engine.partial_order();
  const auto accesses = engine.predicate(4);
  const auto hazardOrder = engine.partial_order();

  for (std::size_t index = 0; index + 1 < nodes.size(); ++index) {
    engine.insert(Fact{
        .predicate = order,
        .arguments = std::array{nodes[index], nodes[index + 1]},
    });
  }
  for (const auto access : {
           std::array{write, nodes[0], firstResource, firstPhase},
           std::array{read, nodes[1], firstResource, firstPhase},
           std::array{read, nodes[2], firstResource, secondPhase},
           std::array{write, nodes[1], secondResource, firstPhase},
           std::array{read, nodes[3], secondResource, firstPhase},
       }) {
    engine.insert(Fact{.predicate = accesses, .arguments = access});
  }

  const Term before{engine.variable()};
  const Term after{engine.variable()};
  const Term resource{engine.variable()};
  const Term phase{engine.variable()};
  const std::array<Term, 2> ordered{before, after};
  const std::array<Term, 4> first{Term{write}, before, resource, phase};
  const std::array<Term, 4> second{Term{read}, after, resource, phase};
  engine.rule(Rule{
      .head = Atom{.predicate = hazardOrder, .arguments = ordered},
      .body =
          std::array{
              Atom{.predicate = order, .arguments = ordered},
              Atom{.predicate = accesses, .arguments = second},
              Atom{.predicate = accesses, .arguments = first},
          },
  });

  const auto queryBefore = engine.variable();
  const auto queryAfter = engine.variable();
  std::size_t count = 0;
  for ([[maybe_unused]] const Substitution substitution : engine.query(Atom{
           .predicate = hazardOrder,
           .arguments =
               std::array<Term, 2>{Term{queryBefore}, Term{queryAfter}},
       })) {
    ++count;
  }
  EXPECT_EQ(count, 3);
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = hazardOrder,
      .arguments = std::array{nodes[0], nodes[3]},
  }));
  EXPECT_FALSE(engine.contains(Fact{
      .predicate = hazardOrder,
      .arguments = std::array{nodes[0], nodes[2]},
  }));
}

TEST(LogicEngine, PartialOrderFilterHandlesIndependentEndpointSelections) {
  Engine engine;
  const std::array nodes{
      engine.constant(),
      engine.constant(),
      engine.constant(),
      engine.constant(),
  };
  const Constant read = engine.constant();
  const Constant write = engine.constant();
  const auto order = engine.partial_order();
  const auto accessKinds = engine.predicate(2);
  const auto hazardOrder = engine.partial_order();

  for (const auto edge : {
           std::array{nodes[0], nodes[1]},
           std::array{nodes[0], nodes[2]},
           std::array{nodes[1], nodes[3]},
           std::array{nodes[2], nodes[3]},
       }) {
    engine.insert(Fact{.predicate = order, .arguments = edge});
  }
  for (const Constant node : {nodes[0], nodes[1]}) {
    engine.insert(Fact{
        .predicate = accessKinds,
        .arguments = std::array{node, write},
    });
  }
  for (const Constant node : {nodes[2], nodes[3]}) {
    engine.insert(Fact{
        .predicate = accessKinds,
        .arguments = std::array{node, read},
    });
  }

  const Term before{engine.variable()};
  const Term after{engine.variable()};
  const std::array<Term, 2> ordered{before, after};
  engine.rule(Rule{
      .head = Atom{.predicate = hazardOrder, .arguments = ordered},
      .body =
          std::array{
              Atom{.predicate = order, .arguments = ordered},
              Atom{.predicate = accessKinds,
                   .arguments = std::array<Term, 2>{before, Term{write}}},
              Atom{.predicate = accessKinds,
                   .arguments = std::array<Term, 2>{after, Term{read}}},
          },
  });

  const auto queryBefore = engine.variable();
  const auto queryAfter = engine.variable();
  std::size_t count = 0;
  for ([[maybe_unused]] const Substitution substitution : engine.query(Atom{
           .predicate = hazardOrder,
           .arguments =
               std::array<Term, 2>{Term{queryBefore}, Term{queryAfter}},
       })) {
    ++count;
  }
  EXPECT_EQ(count, 3);
  EXPECT_FALSE(engine.contains(Fact{
      .predicate = hazardOrder,
      .arguments = std::array{nodes[0], nodes[1]},
  }));
}

TEST(LogicEngine, PartialOrderFilterFallsBackForRepeatedHeadVariables) {
  Engine engine;
  const Constant first = engine.constant();
  const Constant second = engine.constant();
  const Constant read = engine.constant();
  const Constant write = engine.constant();
  const Constant location = engine.constant();
  const auto order = engine.partial_order();
  const auto accesses = engine.predicate(3);
  const auto hazardOrder = engine.partial_order();

  engine.insert(Fact{
      .predicate = order,
      .arguments = std::array{first, second},
  });
  for (const Constant node : {first, second}) {
    engine.insert(Fact{
        .predicate = accesses,
        .arguments = std::array{node, write, location},
    });
    engine.insert(Fact{
        .predicate = accesses,
        .arguments = std::array{node, read, location},
    });
  }

  const Term node{engine.variable()};
  const Term sharedLocation{engine.variable()};
  const std::array<Term, 2> reflexive{node, node};
  engine.rule(Rule{
      .head = Atom{.predicate = hazardOrder, .arguments = reflexive},
      .body =
          std::array{
              Atom{.predicate = order, .arguments = reflexive},
              Atom{.predicate = accesses,
                   .arguments =
                       std::array<Term, 3>{node, Term{write}, sharedLocation}},
              Atom{.predicate = accesses,
                   .arguments =
                       std::array<Term, 3>{node, Term{read}, sharedLocation}},
          },
  });

  const auto before = engine.variable();
  const auto after = engine.variable();
  std::size_t count = 0;
  for ([[maybe_unused]] const Substitution substitution : engine.query(Atom{
           .predicate = hazardOrder,
           .arguments = std::array<Term, 2>{Term{before}, Term{after}},
       })) {
    ++count;
  }
  EXPECT_EQ(count, 0);
}

TEST(LogicEngine, PartialOrderFilterConsumesDerivedSelectorRelations) {
  Engine engine;
  const Constant first = engine.constant();
  const Constant second = engine.constant();
  const Constant third = engine.constant();
  const Constant read = engine.constant();
  const Constant write = engine.constant();
  const Constant location = engine.constant();
  const auto order = engine.partial_order();
  const auto rawAccesses = engine.predicate(3);
  const auto accesses = engine.predicate(3);
  const auto hazardOrder = engine.partial_order();

  engine.insert(Fact{
      .predicate = order,
      .arguments = std::array{first, second},
  });
  engine.insert(Fact{
      .predicate = rawAccesses,
      .arguments = std::array{first, write, location},
  });
  engine.insert(Fact{
      .predicate = rawAccesses,
      .arguments = std::array{second, read, location},
  });

  const Term copiedNode{engine.variable()};
  const Term copiedMode{engine.variable()};
  const Term copiedLocation{engine.variable()};
  const std::array<Term, 3> copiedAccess{copiedNode, copiedMode,
                                         copiedLocation};
  engine.rule(Rule{
      .head = Atom{.predicate = accesses, .arguments = copiedAccess},
      .body =
          std::array{
              Atom{.predicate = rawAccesses, .arguments = copiedAccess},
          },
  });

  const Term before{engine.variable()};
  const Term after{engine.variable()};
  const Term sharedLocation{engine.variable()};
  const std::array<Term, 2> ordered{before, after};
  engine.rule(Rule{
      .head = Atom{.predicate = hazardOrder, .arguments = ordered},
      .body =
          std::array{
              Atom{.predicate = order, .arguments = ordered},
              Atom{.predicate = accesses,
                   .arguments = std::array<Term, 3>{before, Term{write},
                                                    sharedLocation}},
              Atom{.predicate = accesses,
                   .arguments =
                       std::array<Term, 3>{after, Term{read}, sharedLocation}},
          },
  });

  EXPECT_TRUE(engine.contains(Fact{
      .predicate = hazardOrder,
      .arguments = std::array{first, second},
  }));

  engine.insert(Fact{
      .predicate = order,
      .arguments = std::array{second, third},
  });
  engine.insert(Fact{
      .predicate = rawAccesses,
      .arguments = std::array{third, read, location},
  });
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = hazardOrder,
      .arguments = std::array{first, third},
  }));
}

TEST(LogicEngine, PartialOrderHazardFilterMatchesReferenceAcrossSmallDags) {
  struct AccessSpec {
    std::size_t node;
    bool write;
    std::size_t location;
  };
  constexpr std::size_t nodeCount = 4;
  constexpr std::array possibleEdges{
      std::pair{0UZ, 1UZ}, std::pair{0UZ, 2UZ}, std::pair{0UZ, 3UZ},
      std::pair{1UZ, 2UZ}, std::pair{1UZ, 3UZ}, std::pair{2UZ, 3UZ},
  };
  constexpr std::array accessSpecs{
      AccessSpec{0, true, 0},  AccessSpec{1, false, 0}, AccessSpec{1, true, 1},
      AccessSpec{2, false, 1}, AccessSpec{3, true, 0},
  };

  for (uint32_t edgeMask = 0; edgeMask < (1U << possibleEdges.size());
       ++edgeMask) {
    SCOPED_TRACE(edgeMask);
    Engine engine;
    const std::array nodes{
        engine.constant(),
        engine.constant(),
        engine.constant(),
        engine.constant(),
    };
    const Constant read = engine.constant();
    const Constant write = engine.constant();
    const std::array locations{engine.constant(), engine.constant()};
    const auto order = engine.partial_order();
    const auto accesses = engine.predicate(3);
    const auto hazardOrder = engine.partial_order();

    bool reachable[nodeCount][nodeCount]{};
    for (std::size_t edgeIndex = 0; edgeIndex < possibleEdges.size();
         ++edgeIndex) {
      if ((edgeMask & (1U << edgeIndex)) == 0) {
        continue;
      }
      const auto [before, after] = possibleEdges[edgeIndex];
      reachable[before][after] = true;
      engine.insert(Fact{
          .predicate = order,
          .arguments = std::array{nodes[before], nodes[after]},
      });
    }
    for (std::size_t middle = 0; middle < nodeCount; ++middle) {
      for (std::size_t before = 0; before < nodeCount; ++before) {
        for (std::size_t after = 0; after < nodeCount; ++after) {
          reachable[before][after] |=
              reachable[before][middle] && reachable[middle][after];
        }
      }
    }

    for (const AccessSpec access : accessSpecs) {
      engine.insert(Fact{
          .predicate = accesses,
          .arguments =
              std::array{
                  nodes[access.node],
                  access.write ? write : read,
                  locations[access.location],
              },
      });
    }

    const auto addHazardRule = [&](Constant firstMode, Constant secondMode) {
      const Term before{engine.variable()};
      const Term after{engine.variable()};
      const Term location{engine.variable()};
      const std::array<Term, 2> ordered{before, after};
      engine.rule(Rule{
          .head = Atom{.predicate = hazardOrder, .arguments = ordered},
          .body =
              std::array{
                  Atom{.predicate = order, .arguments = ordered},
                  Atom{.predicate = accesses,
                       .arguments = std::array<Term, 3>{before, Term{firstMode},
                                                        location}},
                  Atom{.predicate = accesses,
                       .arguments = std::array<Term, 3>{after, Term{secondMode},
                                                        location}},
              },
      });
    };
    addHazardRule(write, read);
    addHazardRule(write, write);
    addHazardRule(read, write);

    bool expected[nodeCount][nodeCount]{};
    for (const AccessSpec firstAccess : accessSpecs) {
      for (const AccessSpec secondAccess : accessSpecs) {
        if (reachable[firstAccess.node][secondAccess.node] &&
            firstAccess.location == secondAccess.location &&
            (firstAccess.write || secondAccess.write)) {
          expected[firstAccess.node][secondAccess.node] = true;
        }
      }
    }
    for (std::size_t middle = 0; middle < nodeCount; ++middle) {
      for (std::size_t before = 0; before < nodeCount; ++before) {
        for (std::size_t after = 0; after < nodeCount; ++after) {
          expected[before][after] |=
              expected[before][middle] && expected[middle][after];
        }
      }
    }

    for (std::size_t before = 0; before < nodeCount; ++before) {
      for (std::size_t after = 0; after < nodeCount; ++after) {
        EXPECT_EQ(engine.contains(Fact{
                      .predicate = hazardOrder,
                      .arguments = std::array{nodes[before], nodes[after]},
                  }),
                  expected[before][after]);
      }
    }
  }
}

TEST(LogicEngine, PartialOrderFilterHandlesNonalignedResultNodes) {
  Engine engine;
  const Constant unrelated = engine.constant();
  const std::array nodes{
      engine.constant(),
      engine.constant(),
      engine.constant(),
  };
  const Constant read = engine.constant();
  const Constant write = engine.constant();
  const Constant firstLocation = engine.constant();
  const Constant secondLocation = engine.constant();
  const auto order = engine.partial_order();
  const auto accesses = engine.predicate(3);
  const auto hazardOrder = engine.partial_order();

  engine.insert(Fact{
      .predicate = hazardOrder,
      .arguments = std::array{unrelated, nodes[0]},
  });
  for (std::size_t index = 0; index + 1 < nodes.size(); ++index) {
    engine.insert(Fact{
        .predicate = order,
        .arguments = std::array{nodes[index], nodes[index + 1]},
    });
  }
  for (const auto access : {
           std::array{nodes[0], write, firstLocation},
           std::array{nodes[1], read, firstLocation},
           std::array{nodes[1], write, secondLocation},
           std::array{nodes[2], read, secondLocation},
       }) {
    engine.insert(Fact{.predicate = accesses, .arguments = access});
  }

  const Term before{engine.variable()};
  const Term after{engine.variable()};
  const Term location{engine.variable()};
  const std::array<Term, 2> ordered{before, after};
  engine.rule(Rule{
      .head = Atom{.predicate = hazardOrder, .arguments = ordered},
      .body =
          std::array{
              Atom{.predicate = order, .arguments = ordered},
              Atom{.predicate = accesses,
                   .arguments =
                       std::array<Term, 3>{before, Term{write}, location}},
              Atom{.predicate = accesses,
                   .arguments =
                       std::array<Term, 3>{after, Term{read}, location}},
          },
  });

  for (const auto expected : {
           std::array{nodes[0], nodes[1]},
           std::array{nodes[1], nodes[2]},
           std::array{nodes[0], nodes[2]},
           std::array{unrelated, nodes[2]},
       }) {
    EXPECT_TRUE(
        engine.contains(Fact{.predicate = hazardOrder, .arguments = expected}));
  }
}

TEST(LogicEngine, PartialOrderFilterHandlesIdenticalUnarySelectors) {
  Engine engine;
  const std::array nodes{
      engine.constant(),
      engine.constant(),
      engine.constant(),
  };
  const auto order = engine.partial_order();
  const auto selected = engine.predicate(1);
  const auto selectedOrder = engine.partial_order();

  for (std::size_t index = 0; index + 1 < nodes.size(); ++index) {
    engine.insert(Fact{
        .predicate = order,
        .arguments = std::array{nodes[index], nodes[index + 1]},
    });
  }
  for (const Constant node : nodes) {
    engine.insert(Fact{.predicate = selected, .arguments = std::array{node}});
  }

  const Term before{engine.variable()};
  const Term after{engine.variable()};
  const std::array<Term, 2> ordered{before, after};
  engine.rule(Rule{
      .head = Atom{.predicate = selectedOrder, .arguments = ordered},
      .body =
          std::array{
              Atom{.predicate = selected,
                   .arguments = std::array<Term, 1>{before}},
              Atom{.predicate = selected,
                   .arguments = std::array<Term, 1>{after}},
              Atom{.predicate = order, .arguments = ordered},
          },
  });

  const auto queryBefore = engine.variable();
  const auto queryAfter = engine.variable();
  std::size_t count = 0;
  for ([[maybe_unused]] const Substitution substitution : engine.query(Atom{
           .predicate = selectedOrder,
           .arguments =
               std::array<Term, 2>{Term{queryBefore}, Term{queryAfter}},
       })) {
    ++count;
  }
  EXPECT_EQ(count, 3);
}

TEST(LogicEngine, PartialOrderFilterRecomputesAfterAddingHazardRule) {
  Engine engine;
  const std::array nodes{
      engine.constant(),
      engine.constant(),
      engine.constant(),
  };
  const Constant read = engine.constant();
  const Constant write = engine.constant();
  const Constant location = engine.constant();
  const auto order = engine.partial_order();
  const auto accesses = engine.predicate(3);
  const auto hazardOrder = engine.partial_order();

  for (std::size_t index = 0; index + 1 < nodes.size(); ++index) {
    engine.insert(Fact{
        .predicate = order,
        .arguments = std::array{nodes[index], nodes[index + 1]},
    });
  }
  for (const auto access : {
           std::array{nodes[0], write, location},
           std::array{nodes[1], read, location},
           std::array{nodes[2], write, location},
       }) {
    engine.insert(Fact{.predicate = accesses, .arguments = access});
  }

  const auto addHazardRule = [&](Constant firstMode, Constant secondMode) {
    const Term before{engine.variable()};
    const Term after{engine.variable()};
    const Term sharedLocation{engine.variable()};
    const std::array<Term, 2> ordered{before, after};
    engine.rule(Rule{
        .head = Atom{.predicate = hazardOrder, .arguments = ordered},
        .body =
            std::array{
                Atom{.predicate = order, .arguments = ordered},
                Atom{.predicate = accesses,
                     .arguments = std::array<Term, 3>{before, Term{firstMode},
                                                      sharedLocation}},
                Atom{.predicate = accesses,
                     .arguments = std::array<Term, 3>{after, Term{secondMode},
                                                      sharedLocation}},
            },
    });
  };
  addHazardRule(write, read);

  EXPECT_TRUE(engine.contains(Fact{
      .predicate = hazardOrder,
      .arguments = std::array{nodes[0], nodes[1]},
  }));
  EXPECT_FALSE(engine.contains(Fact{
      .predicate = hazardOrder,
      .arguments = std::array{nodes[1], nodes[2]},
  }));

  addHazardRule(read, write);
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = hazardOrder,
      .arguments = std::array{nodes[1], nodes[2]},
  }));
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = hazardOrder,
      .arguments = std::array{nodes[0], nodes[2]},
  }));
}

TEST(LogicEngine, PartialOrderFilterFallsBackForAdditionalBodyLiteral) {
  Engine engine;
  const std::array nodes{
      engine.constant(),
      engine.constant(),
      engine.constant(),
  };
  const Constant read = engine.constant();
  const Constant write = engine.constant();
  const Constant location = engine.constant();
  const auto order = engine.partial_order();
  const auto accesses = engine.predicate(3);
  const auto enabled = engine.predicate(1);
  const auto hazardOrder = engine.partial_order();

  engine.insert(Fact{
      .predicate = order,
      .arguments = std::array{nodes[0], nodes[1]},
  });
  engine.insert(Fact{
      .predicate = order,
      .arguments = std::array{nodes[0], nodes[2]},
  });
  engine.insert(Fact{
      .predicate = accesses,
      .arguments = std::array{nodes[0], write, location},
  });
  for (const Constant node : {nodes[1], nodes[2]}) {
    engine.insert(Fact{
        .predicate = accesses,
        .arguments = std::array{node, read, location},
    });
  }
  engine.insert(Fact{.predicate = enabled, .arguments = std::array{nodes[1]}});

  const Term before{engine.variable()};
  const Term after{engine.variable()};
  const Term sharedLocation{engine.variable()};
  const std::array<Term, 2> ordered{before, after};
  engine.rule(Rule{
      .head = Atom{.predicate = hazardOrder, .arguments = ordered},
      .body =
          std::array{
              Atom{.predicate = order, .arguments = ordered},
              Atom{.predicate = accesses,
                   .arguments = std::array<Term, 3>{before, Term{write},
                                                    sharedLocation}},
              Atom{.predicate = accesses,
                   .arguments =
                       std::array<Term, 3>{after, Term{read}, sharedLocation}},
              Atom{.predicate = enabled,
                   .arguments = std::array<Term, 1>{after}},
          },
  });

  EXPECT_TRUE(engine.contains(Fact{
      .predicate = hazardOrder,
      .arguments = std::array{nodes[0], nodes[1]},
  }));
  EXPECT_FALSE(engine.contains(Fact{
      .predicate = hazardOrder,
      .arguments = std::array{nodes[0], nodes[2]},
  }));
}

TEST(LogicEngine, PartialOrderFilterFallsBackForRepeatedSharedVariable) {
  Engine engine;
  const std::array nodes{
      engine.constant(),
      engine.constant(),
      engine.constant(),
  };
  const Constant read = engine.constant();
  const Constant write = engine.constant();
  const Constant firstKey = engine.constant();
  const Constant secondKey = engine.constant();
  const auto order = engine.partial_order();
  const auto accesses = engine.predicate(4);
  const auto hazardOrder = engine.partial_order();

  engine.insert(Fact{
      .predicate = order,
      .arguments = std::array{nodes[0], nodes[1]},
  });
  engine.insert(Fact{
      .predicate = order,
      .arguments = std::array{nodes[0], nodes[2]},
  });
  engine.insert(Fact{
      .predicate = accesses,
      .arguments = std::array{nodes[0], write, firstKey, firstKey},
  });
  engine.insert(Fact{
      .predicate = accesses,
      .arguments = std::array{nodes[1], read, firstKey, firstKey},
  });
  engine.insert(Fact{
      .predicate = accesses,
      .arguments = std::array{nodes[2], read, firstKey, secondKey},
  });

  const Term before{engine.variable()};
  const Term after{engine.variable()};
  const Term key{engine.variable()};
  const std::array<Term, 2> ordered{before, after};
  engine.rule(Rule{
      .head = Atom{.predicate = hazardOrder, .arguments = ordered},
      .body =
          std::array{
              Atom{.predicate = order, .arguments = ordered},
              Atom{.predicate = accesses,
                   .arguments =
                       std::array<Term, 4>{before, Term{write}, key, key}},
              Atom{.predicate = accesses,
                   .arguments =
                       std::array<Term, 4>{after, Term{read}, key, key}},
          },
  });

  EXPECT_TRUE(engine.contains(Fact{
      .predicate = hazardOrder,
      .arguments = std::array{nodes[0], nodes[1]},
  }));
  EXPECT_FALSE(engine.contains(Fact{
      .predicate = hazardOrder,
      .arguments = std::array{nodes[0], nodes[2]},
  }));
}

TEST(LogicEngine, DagCoverAndIntervalHandleBranchesAndEviction) {
  Engine engine;
  const std::array nodes{
      engine.constant(), engine.constant(), engine.constant(),
      engine.constant(), engine.constant(),
  };
  const auto order = engine.partial_order();
  const auto immediate = engine.cover(order);
  const auto selected = engine.predicate(1);
  const auto intersects = engine.interval_intersects(order, selected);
  const auto copiedCover = engine.predicate(2);

  for (const auto edge : {
           std::array{nodes[0], nodes[1]},
           std::array{nodes[0], nodes[2]},
           std::array{nodes[1], nodes[3]},
           std::array{nodes[2], nodes[3]},
           std::array{nodes[0], nodes[3]},
           std::array{nodes[3], nodes[4]},
       }) {
    engine.insert(Fact{.predicate = order, .arguments = edge});
  }
  for (const Constant node : {nodes[1], nodes[2], nodes[3]}) {
    const std::array arguments{node};
    engine.insert(Fact{.predicate = selected, .arguments = arguments});
  }

  const Term before{engine.variable()};
  const Term after{engine.variable()};
  const std::array<Term, 2> pair{before, after};
  const std::array copyBody{Atom{.predicate = immediate, .arguments = pair}};
  engine.rule(Rule{
      .head = Atom{.predicate = copiedCover, .arguments = pair},
      .body = copyBody,
  });

  const std::array firstBranch{nodes[0], nodes[1]};
  const std::array redundantEdge{nodes[0], nodes[3]};
  const std::array tail{nodes[3], nodes[4]};
  EXPECT_TRUE(engine.contains(
      Fact{.predicate = copiedCover, .arguments = firstBranch}));
  EXPECT_FALSE(engine.contains(
      Fact{.predicate = immediate, .arguments = redundantEdge}));
  EXPECT_TRUE(engine.contains(Fact{.predicate = immediate, .arguments = tail}));

  const std::array wholeInterval{nodes[0], nodes[4]};
  const std::array branchToEnd{nodes[1], nodes[4]};
  const std::array selectedEndpoint{nodes[0], nodes[1]};
  EXPECT_TRUE(engine.contains(
      Fact{.predicate = intersects, .arguments = wholeInterval}));
  EXPECT_TRUE(
      engine.contains(Fact{.predicate = intersects, .arguments = branchToEnd}));
  EXPECT_FALSE(engine.contains(
      Fact{.predicate = intersects, .arguments = selectedEndpoint}));

  engine.setTableCacheLimit(0);
  EXPECT_TRUE(engine.contains(
      Fact{.predicate = copiedCover, .arguments = firstBranch}));
  EXPECT_TRUE(engine.contains(
      Fact{.predicate = intersects, .arguments = wholeInterval}));
}

TEST(LogicEngine, DagUniqueCoverFiltersComparableAlternatives) {
  Engine engine;
  const std::array nodes{
      engine.constant(), engine.constant(), engine.constant(),
      engine.constant(), engine.constant(), engine.constant(),
      engine.constant(),
  };
  const auto order = engine.partial_order();
  const auto comparability = engine.partial_order();
  const auto unique = engine.unique_cover(order, comparability);

  for (const auto edge : {
           std::array{nodes[0], nodes[1]},
           std::array{nodes[0], nodes[2]},
           std::array{nodes[3], nodes[1]},
           std::array{nodes[4], nodes[5]},
           std::array{nodes[4], nodes[6]},
       }) {
    engine.insert(Fact{.predicate = order, .arguments = edge});
  }
  for (const auto edge : {
           std::array{nodes[1], nodes[2]},
           std::array{nodes[0], nodes[3]},
       }) {
    engine.insert(Fact{.predicate = comparability, .arguments = edge});
  }

  const std::array ambiguousOutgoing{nodes[0], nodes[2]};
  const std::array ambiguousIncoming{nodes[3], nodes[1]};
  const std::array initiallyUniqueA{nodes[4], nodes[5]};
  const std::array initiallyUniqueB{nodes[4], nodes[6]};
  EXPECT_FALSE(engine.contains(
      Fact{.predicate = unique, .arguments = ambiguousOutgoing}));
  EXPECT_FALSE(engine.contains(
      Fact{.predicate = unique, .arguments = ambiguousIncoming}));
  EXPECT_TRUE(engine.contains(
      Fact{.predicate = unique, .arguments = initiallyUniqueA}));
  EXPECT_TRUE(engine.contains(
      Fact{.predicate = unique, .arguments = initiallyUniqueB}));

  const std::array newComparability{nodes[5], nodes[6]};
  engine.insert(
      Fact{.predicate = comparability, .arguments = newComparability});
  EXPECT_FALSE(engine.contains(
      Fact{.predicate = unique, .arguments = initiallyUniqueA}));
  EXPECT_FALSE(engine.contains(
      Fact{.predicate = unique, .arguments = initiallyUniqueB}));

  engine.setTableCacheLimit(0);
  EXPECT_FALSE(engine.contains(
      Fact{.predicate = unique, .arguments = ambiguousOutgoing}));
}

TEST(LogicEngine, NegatedDagIntervalUsesBoundMembershipAndUpdates) {
  Engine engine;
  const std::array nodes{
      engine.constant(),
      engine.constant(),
      engine.constant(),
      engine.constant(),
  };
  const auto order = engine.partial_order();
  const auto selected = engine.predicate(1);
  const auto intersects = engine.interval_intersects(order, selected);
  const auto clear = engine.predicate(2);

  for (std::size_t index = 0; index + 1 < nodes.size(); ++index) {
    const std::array edge{nodes[index], nodes[index + 1]};
    engine.insert(Fact{.predicate = order, .arguments = edge});
  }
  const std::array selectedNode{nodes[2]};
  engine.insert(Fact{.predicate = selected, .arguments = selectedNode});

  const Term before{engine.variable()};
  const Term after{engine.variable()};
  const std::array<Term, 2> pair{before, after};
  const std::array body{Atom{.predicate = order, .arguments = pair}};
  const std::array negativeBody{
      Atom{.predicate = intersects, .arguments = pair}};
  engine.rule(Rule{
      .head = Atom{.predicate = clear, .arguments = pair},
      .body = body,
      .negativeBody = negativeBody,
  });

  const std::array wholeInterval{nodes[0], nodes[3]};
  const std::array selectedEndpoint{nodes[0], nodes[2]};
  EXPECT_FALSE(
      engine.contains(Fact{.predicate = clear, .arguments = wholeInterval}));
  EXPECT_TRUE(
      engine.contains(Fact{.predicate = clear, .arguments = selectedEndpoint}));

  const std::array additionalSelectedNode{nodes[1]};
  engine.insert(
      Fact{.predicate = selected, .arguments = additionalSelectedNode});
  EXPECT_FALSE(
      engine.contains(Fact{.predicate = clear, .arguments = selectedEndpoint}));

  engine.setTableCacheLimit(0);
  EXPECT_FALSE(
      engine.contains(Fact{.predicate = clear, .arguments = wholeInterval}));
}

TEST(LogicEngine, DiscoversOrdinaryClosureCoverAndIntervalRules) {
  Engine engine;
  const std::array nodes{
      engine.constant(),
      engine.constant(),
      engine.constant(),
      engine.constant(),
  };
  const auto order = engine.predicate(2);
  const auto hasMiddle = engine.predicate(2);
  const auto immediate = engine.predicate(2);
  const auto selected = engine.predicate(1);
  const auto intersects = engine.predicate(2);

  for (std::size_t index = 0; index + 1 < nodes.size(); ++index) {
    const std::array edge{nodes[index], nodes[index + 1]};
    engine.insert(Fact{.predicate = order, .arguments = edge});
  }
  const std::array selectedNode{nodes[2]};
  engine.insert(Fact{.predicate = selected, .arguments = selectedNode});

  const Term before{engine.variable()};
  const Term middle{engine.variable()};
  const Term after{engine.variable()};
  const std::array<Term, 2> beforeAfter{before, after};
  const std::array<Term, 2> beforeMiddle{before, middle};
  const std::array<Term, 2> middleAfter{middle, after};
  const std::array closureBody{
      Atom{.predicate = order, .arguments = middleAfter},
      Atom{.predicate = order, .arguments = beforeMiddle},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = order, .arguments = beforeAfter},
      .body = closureBody,
  });

  const Term helperBefore{engine.variable()};
  const Term helperMiddle{engine.variable()};
  const Term helperAfter{engine.variable()};
  const std::array<Term, 2> helperEndpoints{helperBefore, helperAfter};
  const std::array<Term, 2> helperFirst{helperBefore, helperMiddle};
  const std::array<Term, 2> helperSecond{helperMiddle, helperAfter};
  const std::array helperBody{
      Atom{.predicate = order, .arguments = helperSecond},
      Atom{.predicate = order, .arguments = helperFirst},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = hasMiddle, .arguments = helperEndpoints},
      .body = helperBody,
  });

  const Term coverBefore{engine.variable()};
  const Term coverAfter{engine.variable()};
  const std::array<Term, 2> coverPair{coverBefore, coverAfter};
  const std::array coverBody{Atom{.predicate = order, .arguments = coverPair}};
  const std::array coverNegativeBody{
      Atom{.predicate = hasMiddle, .arguments = coverPair}};
  engine.rule(Rule{
      .head = Atom{.predicate = immediate, .arguments = coverPair},
      .body = coverBody,
      .negativeBody = coverNegativeBody,
  });

  const Term intervalBefore{engine.variable()};
  const Term intervalMiddle{engine.variable()};
  const Term intervalAfter{engine.variable()};
  const std::array<Term, 2> intervalEndpoints{intervalBefore, intervalAfter};
  const std::array<Term, 2> intervalFirst{intervalBefore, intervalMiddle};
  const std::array<Term, 2> intervalSecond{intervalMiddle, intervalAfter};
  const std::array<Term, 1> intervalSelected{intervalMiddle};
  const std::array intervalBody{
      Atom{.predicate = selected, .arguments = intervalSelected},
      Atom{.predicate = order, .arguments = intervalSecond},
      Atom{.predicate = order, .arguments = intervalFirst},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = intersects, .arguments = intervalEndpoints},
      .body = intervalBody,
  });

  const std::array adjacent{nodes[1], nodes[2]};
  const std::array nonAdjacent{nodes[0], nodes[2]};
  const std::array wholeInterval{nodes[0], nodes[3]};
  EXPECT_TRUE(
      engine.contains(Fact{.predicate = immediate, .arguments = adjacent}));
  EXPECT_FALSE(
      engine.contains(Fact{.predicate = immediate, .arguments = nonAdjacent}));
  EXPECT_TRUE(engine.contains(
      Fact{.predicate = intersects, .arguments = wholeInterval}));

  engine.insert(Fact{.predicate = immediate, .arguments = nonAdjacent});
  EXPECT_TRUE(
      engine.contains(Fact{.predicate = immediate, .arguments = nonAdjacent}));
}

TEST(LogicEngine, FallsBackWhenAnInferredClosureBecomesCyclic) {
  Engine engine;
  const Constant a = engine.constant();
  const Constant b = engine.constant();
  const Constant c = engine.constant();
  const auto order = engine.predicate(2);

  for (const auto edge : {
           std::array{a, b},
           std::array{b, c},
       }) {
    engine.insert(Fact{.predicate = order, .arguments = edge});
  }
  const Term before{engine.variable()};
  const Term middle{engine.variable()};
  const Term after{engine.variable()};
  const std::array<Term, 2> beforeAfter{before, after};
  const std::array<Term, 2> beforeMiddle{before, middle};
  const std::array<Term, 2> middleAfter{middle, after};
  const std::array body{
      Atom{.predicate = order, .arguments = beforeMiddle},
      Atom{.predicate = order, .arguments = middleAfter},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = order, .arguments = beforeAfter},
      .body = body,
  });

  const std::array ac{a, c};
  EXPECT_TRUE(engine.contains(Fact{.predicate = order, .arguments = ac}));

  const std::array closingEdge{c, a};
  engine.insert(Fact{.predicate = order, .arguments = closingEdge});
  for (const Constant node : {a, b, c}) {
    const std::array reflexive{node, node};
    EXPECT_TRUE(
        engine.contains(Fact{.predicate = order, .arguments = reflexive}));
  }
}

TEST(LogicEngine, DiscoversBothLinearClosureOrientations) {
  Engine engine;
  const std::array nodes{
      engine.constant(), engine.constant(), engine.constant(),
      engine.constant(), engine.constant(),
  };
  const auto next = engine.predicate(2);
  const auto leftRecursive = engine.predicate(2);
  const auto rightRecursive = engine.predicate(2);

  for (std::size_t index = 0; index + 2 < nodes.size(); ++index) {
    const std::array edge{nodes[index], nodes[index + 1]};
    engine.insert(Fact{.predicate = next, .arguments = edge});
  }

  const auto addSeed = [&](auto closure) {
    const Term before{engine.variable()};
    const Term after{engine.variable()};
    const std::array<Term, 2> pair{before, after};
    const std::array body{Atom{.predicate = next, .arguments = pair}};
    engine.rule(Rule{
        .head = Atom{.predicate = closure, .arguments = pair},
        .body = body,
    });
  };
  addSeed(leftRecursive);
  addSeed(rightRecursive);

  {
    const Term before{engine.variable()};
    const Term middle{engine.variable()};
    const Term after{engine.variable()};
    const std::array<Term, 2> head{before, after};
    const std::array<Term, 2> first{before, middle};
    const std::array<Term, 2> second{middle, after};
    const std::array body{
        Atom{.predicate = leftRecursive, .arguments = second},
        Atom{.predicate = next, .arguments = first},
    };
    engine.rule(Rule{
        .head = Atom{.predicate = leftRecursive, .arguments = head},
        .body = body,
    });
  }
  {
    const Term before{engine.variable()};
    const Term middle{engine.variable()};
    const Term after{engine.variable()};
    const std::array<Term, 2> head{before, after};
    const std::array<Term, 2> first{before, middle};
    const std::array<Term, 2> second{middle, after};
    const std::array body{
        Atom{.predicate = next, .arguments = second},
        Atom{.predicate = rightRecursive, .arguments = first},
    };
    engine.rule(Rule{
        .head = Atom{.predicate = rightRecursive, .arguments = head},
        .body = body,
    });
  }

  const std::array initialEndpoints{nodes[0], nodes[3]};
  EXPECT_TRUE(engine.contains(
      Fact{.predicate = leftRecursive, .arguments = initialEndpoints}));
  EXPECT_TRUE(engine.contains(
      Fact{.predicate = rightRecursive, .arguments = initialEndpoints}));

  const std::array appendedEdge{nodes[3], nodes[4]};
  engine.insert(Fact{.predicate = next, .arguments = appendedEdge});
  const std::array extendedEndpoints{nodes[0], nodes[4]};
  EXPECT_TRUE(engine.contains(
      Fact{.predicate = leftRecursive, .arguments = extendedEndpoints}));
  EXPECT_TRUE(engine.contains(
      Fact{.predicate = rightRecursive, .arguments = extendedEndpoints}));

  const std::array closingEdge{nodes[4], nodes[0]};
  engine.insert(Fact{.predicate = next, .arguments = closingEdge});
  const std::array leftReflexive{nodes[0], nodes[0]};
  const std::array rightReflexive{nodes[2], nodes[2]};
  EXPECT_TRUE(engine.contains(
      Fact{.predicate = leftRecursive, .arguments = leftReflexive}));
  EXPECT_TRUE(engine.contains(
      Fact{.predicate = rightRecursive, .arguments = rightReflexive}));
}

TEST(LogicEngine, InvalidatesAnswersThatTransitivelyDependOnNegation) {
  Engine engine;
  const Constant a = engine.constant();
  const Constant b = engine.constant();
  const Constant c = engine.constant();
  const auto ordered = engine.predicate(2);
  const auto indirect = engine.predicate(2);
  const auto reduced = engine.predicate(2);
  const auto selected = engine.predicate(2);

  const std::array initialOrder{a, c};
  engine.insert(Fact{
      .predicate = ordered,
      .arguments = initialOrder,
  });

  const Term before{engine.variable()};
  const Term middle{engine.variable()};
  const Term after{engine.variable()};
  const std::array<Term, 2> candidate{before, after};
  const std::array<Term, 2> firstHalf{before, middle};
  const std::array<Term, 2> secondHalf{middle, after};
  const std::array indirectBody{
      Atom{.predicate = ordered, .arguments = firstHalf},
      Atom{.predicate = ordered, .arguments = secondHalf},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = indirect, .arguments = candidate},
      .body = indirectBody,
  });
  const std::array reductionBody{
      Atom{.predicate = ordered, .arguments = candidate},
  };
  const std::array negativeBody{
      Atom{.predicate = indirect, .arguments = candidate},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = reduced, .arguments = candidate},
      .body = reductionBody,
      .negativeBody = negativeBody,
  });
  const std::array selectionBody{
      Atom{.predicate = reduced, .arguments = candidate},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = selected, .arguments = candidate},
      .body = selectionBody,
  });

  EXPECT_TRUE(engine.contains(Fact{
      .predicate = selected,
      .arguments = initialOrder,
  }));

  const std::array firstStep{a, b};
  const std::array secondStep{b, c};
  engine.insert(Fact{.predicate = ordered, .arguments = firstStep});
  engine.insert(Fact{.predicate = ordered, .arguments = secondStep});

  EXPECT_FALSE(engine.contains(Fact{
      .predicate = selected,
      .arguments = initialOrder,
  }));
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = selected,
      .arguments = firstStep,
  }));
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = selected,
      .arguments = secondStep,
  }));
}

TEST(LogicEngine, RecomputesNegatedAnswersAfterRuleInsertion) {
  Engine engine;
  const Constant a = engine.constant();
  const Constant b = engine.constant();
  const Constant c = engine.constant();
  const auto ordered = engine.predicate(2);
  const auto step = engine.predicate(2);
  const auto indirect = engine.predicate(2);
  const auto reduced = engine.predicate(2);

  const std::array candidateConstants{a, c};
  const std::array firstStepConstants{a, b};
  const std::array secondStepConstants{b, c};
  engine.insert(Fact{.predicate = ordered, .arguments = candidateConstants});
  engine.insert(Fact{.predicate = step, .arguments = firstStepConstants});
  engine.insert(Fact{.predicate = step, .arguments = secondStepConstants});

  const Term before{engine.variable()};
  const Term middle{engine.variable()};
  const Term after{engine.variable()};
  const std::array<Term, 2> candidate{before, after};
  const std::array reductionBody{
      Atom{.predicate = ordered, .arguments = candidate},
  };
  const std::array negativeBody{
      Atom{.predicate = indirect, .arguments = candidate},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = reduced, .arguments = candidate},
      .body = reductionBody,
      .negativeBody = negativeBody,
  });

  EXPECT_TRUE(engine.contains(Fact{
      .predicate = reduced,
      .arguments = candidateConstants,
  }));

  const std::array<Term, 2> firstHalf{before, middle};
  const std::array<Term, 2> secondHalf{middle, after};
  const std::array indirectBody{
      Atom{.predicate = step, .arguments = firstHalf},
      Atom{.predicate = step, .arguments = secondHalf},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = indirect, .arguments = candidate},
      .body = indirectBody,
  });

  EXPECT_FALSE(engine.contains(Fact{
      .predicate = reduced,
      .arguments = candidateConstants,
  }));
}

TEST(LogicEngine, NegatesARecursivelyDerivedLowerStratum) {
  Engine engine;
  const Constant a = engine.constant();
  const Constant b = engine.constant();
  const Constant c = engine.constant();
  const auto node = engine.predicate(1);
  const auto edge = engine.predicate(2);
  const auto path = engine.predicate(2);
  const auto unreachable = engine.predicate(2);

  for (const Constant value : {a, b, c}) {
    const std::array arguments{value};
    engine.insert(Fact{.predicate = node, .arguments = arguments});
  }
  for (const std::array arguments : {
           std::array{a, b},
           std::array{b, c},
       }) {
    engine.insert(Fact{.predicate = edge, .arguments = arguments});
  }

  const Term baseFrom{engine.variable()};
  const Term baseTo{engine.variable()};
  const std::array<Term, 2> basePair{baseFrom, baseTo};
  const std::array baseBody{
      Atom{.predicate = edge, .arguments = basePair},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = path, .arguments = basePair},
      .body = baseBody,
  });

  const Term from{engine.variable()};
  const Term middle{engine.variable()};
  const Term to{engine.variable()};
  const std::array<Term, 2> firstHalf{from, middle};
  const std::array<Term, 2> secondHalf{middle, to};
  const std::array<Term, 2> endpoints{from, to};
  const std::array recursiveBody{
      Atom{.predicate = edge, .arguments = firstHalf},
      Atom{.predicate = path, .arguments = secondHalf},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = path, .arguments = endpoints},
      .body = recursiveBody,
  });

  const std::array<Term, 1> fromNode{from};
  const std::array<Term, 1> toNode{to};
  const std::array candidateBody{
      Atom{.predicate = node, .arguments = fromNode},
      Atom{.predicate = node, .arguments = toNode},
  };
  const std::array negativeBody{
      Atom{.predicate = path, .arguments = endpoints},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = unreachable, .arguments = endpoints},
      .body = candidateBody,
      .negativeBody = negativeBody,
  });

  const auto queryFrom = engine.variable();
  const auto queryTo = engine.variable();
  std::vector<std::pair<Constant, Constant>> answers;
  for (const Substitution substitution : engine.query(Atom{
           .predicate = unreachable,
           .arguments = std::array<Term, 2>{Term{queryFrom}, Term{queryTo}},
       })) {
    ASSERT_EQ(substitution.arguments.size(), 2);
    answers.emplace_back(substitution.arguments[0], substitution.arguments[1]);
  }

  EXPECT_EQ(answers.size(), 6);
  EXPECT_EQ(std::ranges::find(answers, std::pair{a, c}), answers.end());
  EXPECT_NE(std::ranges::find(answers, std::pair{c, a}), answers.end());
  EXPECT_NE(std::ranges::find(answers, std::pair{a, a}), answers.end());

  const std::array closingEdge{c, a};
  engine.insert(Fact{.predicate = edge, .arguments = closingEdge});

  std::size_t unreachableCount = 0;
  for ([[maybe_unused]] const Substitution substitution : engine.query(Atom{
           .predicate = unreachable,
           .arguments = std::array<Term, 2>{Term{queryFrom}, Term{queryTo}},
       })) {
    ++unreachableCount;
  }
  EXPECT_EQ(unreachableCount, 0);
}

TEST(LogicEngine, RequiresEveryNegatedLiteralToBeAbsent) {
  Engine engine;
  const Constant available = engine.constant();
  const Constant disabledValue = engine.constant();
  const Constant hiddenValue = engine.constant();
  const Constant both = engine.constant();
  const auto item = engine.predicate(1);
  const auto disabled = engine.predicate(1);
  const auto hidden = engine.predicate(1);
  const auto selectable = engine.predicate(1);

  for (const Constant value : {available, disabledValue, hiddenValue, both}) {
    const std::array arguments{value};
    engine.insert(Fact{.predicate = item, .arguments = arguments});
  }
  for (const Constant value : {disabledValue, both}) {
    const std::array arguments{value};
    engine.insert(Fact{.predicate = disabled, .arguments = arguments});
  }
  for (const Constant value : {hiddenValue, both}) {
    const std::array arguments{value};
    engine.insert(Fact{.predicate = hidden, .arguments = arguments});
  }

  const Term value{engine.variable()};
  const std::array<Term, 1> arguments{value};
  const std::array body{
      Atom{.predicate = item, .arguments = arguments},
  };
  const std::array negativeBody{
      Atom{.predicate = disabled, .arguments = arguments},
      Atom{.predicate = hidden, .arguments = arguments},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = selectable, .arguments = arguments},
      .body = body,
      .negativeBody = negativeBody,
  });

  const auto queryVariable = engine.variable();
  std::vector<Constant> answers;
  for (const Substitution substitution : engine.query(Atom{
           .predicate = selectable,
           .arguments = std::array<Term, 1>{Term{queryVariable}},
       })) {
    ASSERT_EQ(substitution.arguments.size(), 1);
    answers.push_back(substitution.arguments[0]);
  }

  ASSERT_EQ(answers.size(), 1);
  EXPECT_EQ(answers.front(), available);
}

TEST(LogicEngine, EvaluatesSuccessiveNegativeStrataAndInvalidatesThem) {
  Engine engine;
  const auto ready = engine.predicate(0);
  const auto stalled = engine.predicate(0);
  const auto running = engine.predicate(0);
  const std::array<Term, 0> noArguments{};
  const std::array<Atom, 0> noPositiveBody{};
  const std::array stalledNegativeBody{
      Atom{.predicate = ready, .arguments = noArguments},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = stalled, .arguments = noArguments},
      .body = noPositiveBody,
      .negativeBody = stalledNegativeBody,
  });
  const std::array runningNegativeBody{
      Atom{.predicate = stalled, .arguments = noArguments},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = running, .arguments = noArguments},
      .body = noPositiveBody,
      .negativeBody = runningNegativeBody,
  });

  const std::array<Constant, 0> noConstants{};
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = stalled,
      .arguments = noConstants,
  }));
  EXPECT_FALSE(engine.contains(Fact{
      .predicate = running,
      .arguments = noConstants,
  }));

  engine.insert(Fact{.predicate = ready, .arguments = noConstants});

  EXPECT_FALSE(engine.contains(Fact{
      .predicate = stalled,
      .arguments = noConstants,
  }));
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = running,
      .arguments = noConstants,
  }));
}

TEST(LogicEngine, GroundsRepeatedVariablesBeforeNegation) {
  Engine engine;
  const Constant reflexive = engine.constant();
  const Constant irreflexive = engine.constant();
  const auto node = engine.predicate(1);
  const auto edge = engine.predicate(2);
  const auto withoutSelfEdge = engine.predicate(1);

  for (const Constant value : {reflexive, irreflexive}) {
    const std::array arguments{value};
    engine.insert(Fact{.predicate = node, .arguments = arguments});
  }
  const std::array selfEdge{reflexive, reflexive};
  engine.insert(Fact{.predicate = edge, .arguments = selfEdge});

  const Term value{engine.variable()};
  const std::array<Term, 1> nodeArguments{value};
  const std::array<Term, 2> repeatedArguments{value, value};
  const std::array body{
      Atom{.predicate = node, .arguments = nodeArguments},
  };
  const std::array negativeBody{
      Atom{.predicate = edge, .arguments = repeatedArguments},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = withoutSelfEdge, .arguments = nodeArguments},
      .body = body,
      .negativeBody = negativeBody,
  });

  const std::array reflexiveArguments{reflexive};
  const std::array irreflexiveArguments{irreflexive};
  EXPECT_FALSE(engine.contains(Fact{
      .predicate = withoutSelfEdge,
      .arguments = reflexiveArguments,
  }));
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = withoutSelfEdge,
      .arguments = irreflexiveArguments,
  }));
}

TEST(LogicEngine, RecomputesEvictedNegationTables) {
  Engine engine;
  engine.setTableCacheLimit(0);
  const Constant value = engine.constant();
  const auto item = engine.predicate(1);
  const auto blocked = engine.predicate(1);
  const auto allowed = engine.predicate(1);
  const std::array constants{value};
  engine.insert(Fact{.predicate = item, .arguments = constants});

  const Term variable{engine.variable()};
  const std::array<Term, 1> arguments{variable};
  const std::array body{
      Atom{.predicate = item, .arguments = arguments},
  };
  const std::array negativeBody{
      Atom{.predicate = blocked, .arguments = arguments},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = allowed, .arguments = arguments},
      .body = body,
      .negativeBody = negativeBody,
  });

  EXPECT_TRUE(engine.contains(Fact{
      .predicate = allowed,
      .arguments = constants,
  }));
  EXPECT_EQ(engine.tableCacheSize(), 0);

  engine.insert(Fact{.predicate = blocked, .arguments = constants});

  EXPECT_FALSE(engine.contains(Fact{
      .predicate = allowed,
      .arguments = constants,
  }));
  EXPECT_EQ(engine.tableCacheSize(), 0);
}

TEST(LogicEngine, RecomputesExistingStrataAfterRuleInsertion) {
  Engine engine;
  const auto outer = engine.predicate(0);
  const auto middle = engine.predicate(0);
  const auto inner = engine.predicate(0);
  const std::array<Term, 0> noArguments{};
  const std::array<Atom, 0> noPositiveBody{};
  const std::array outerNegativeBody{
      Atom{.predicate = middle, .arguments = noArguments},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = outer, .arguments = noArguments},
      .body = noPositiveBody,
      .negativeBody = outerNegativeBody,
  });

  const std::array<Constant, 0> noConstants{};
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = outer,
      .arguments = noConstants,
  }));

  const std::array middleNegativeBody{
      Atom{.predicate = inner, .arguments = noArguments},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = middle, .arguments = noArguments},
      .body = noPositiveBody,
      .negativeBody = middleNegativeBody,
  });

  EXPECT_TRUE(engine.contains(Fact{
      .predicate = middle,
      .arguments = noConstants,
  }));
  EXPECT_FALSE(engine.contains(Fact{
      .predicate = outer,
      .arguments = noConstants,
  }));

  engine.insert(Fact{.predicate = inner, .arguments = noConstants});

  EXPECT_FALSE(engine.contains(Fact{
      .predicate = middle,
      .arguments = noConstants,
  }));
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = outer,
      .arguments = noConstants,
  }));
}

TEST(LogicEngine, SupportsPositiveRecursionAboveANegatedDependency) {
  Engine engine;
  const Constant available = engine.constant();
  const Constant blockedValue = engine.constant();
  const auto domain = engine.predicate(1);
  const auto blocked = engine.predicate(1);
  const auto seed = engine.predicate(1);
  const auto first = engine.predicate(1);
  const auto second = engine.predicate(1);

  for (const Constant value : {available, blockedValue}) {
    const std::array arguments{value};
    engine.insert(Fact{.predicate = domain, .arguments = arguments});
  }
  const std::array blockedArguments{blockedValue};
  engine.insert(Fact{.predicate = blocked, .arguments = blockedArguments});

  const Term value{engine.variable()};
  const std::array<Term, 1> arguments{value};
  const std::array seedBody{
      Atom{.predicate = domain, .arguments = arguments},
  };
  const std::array seedNegativeBody{
      Atom{.predicate = blocked, .arguments = arguments},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = seed, .arguments = arguments},
      .body = seedBody,
      .negativeBody = seedNegativeBody,
  });
  const std::array firstBaseBody{
      Atom{.predicate = seed, .arguments = arguments},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = first, .arguments = arguments},
      .body = firstBaseBody,
  });
  const std::array secondBody{
      Atom{.predicate = first, .arguments = arguments},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = second, .arguments = arguments},
      .body = secondBody,
  });
  const std::array recursiveBody{
      Atom{.predicate = second, .arguments = arguments},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = first, .arguments = arguments},
      .body = recursiveBody,
  });

  const std::array availableArguments{available};
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = second,
      .arguments = availableArguments,
  }));
  EXPECT_FALSE(engine.contains(Fact{
      .predicate = second,
      .arguments = blockedArguments,
  }));

  engine.insert(Fact{.predicate = blocked, .arguments = availableArguments});

  EXPECT_FALSE(engine.contains(Fact{
      .predicate = second,
      .arguments = availableArguments,
  }));
}

TEST(LogicEngine, EvaluatesNegationInsideARecursiveRule) {
  Engine engine;
  const Constant a = engine.constant();
  const Constant b = engine.constant();
  const Constant c = engine.constant();
  const auto seed = engine.predicate(1);
  const auto edge = engine.predicate(2);
  const auto blocked = engine.predicate(1);
  const auto reachable = engine.predicate(1);

  const std::array seedArguments{a};
  engine.insert(Fact{.predicate = seed, .arguments = seedArguments});
  for (const std::array arguments : {
           std::array{a, b},
           std::array{a, c},
       }) {
    engine.insert(Fact{.predicate = edge, .arguments = arguments});
  }
  const std::array blockedArguments{b};
  engine.insert(Fact{.predicate = blocked, .arguments = blockedArguments});

  const Term base{engine.variable()};
  const std::array<Term, 1> baseArguments{base};
  const std::array baseBody{
      Atom{.predicate = seed, .arguments = baseArguments},
  };
  const std::array baseNegativeBody{
      Atom{.predicate = blocked, .arguments = baseArguments},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = reachable, .arguments = baseArguments},
      .body = baseBody,
      .negativeBody = baseNegativeBody,
  });

  const Term from{engine.variable()};
  const Term to{engine.variable()};
  const std::array<Term, 1> fromArguments{from};
  const std::array<Term, 1> toArguments{to};
  const std::array<Term, 2> edgeArguments{from, to};
  const std::array recursiveBody{
      Atom{.predicate = reachable, .arguments = fromArguments},
      Atom{.predicate = edge, .arguments = edgeArguments},
  };
  const std::array recursiveNegativeBody{
      Atom{.predicate = blocked, .arguments = toArguments},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = reachable, .arguments = toArguments},
      .body = recursiveBody,
      .negativeBody = recursiveNegativeBody,
  });

  const auto queryVariable = engine.variable();
  std::vector<Constant> answers;
  for (const Substitution substitution : engine.query(Atom{
           .predicate = reachable,
           .arguments = std::array<Term, 1>{Term{queryVariable}},
       })) {
    ASSERT_EQ(substitution.arguments.size(), 1);
    answers.push_back(substitution.arguments[0]);
  }
  EXPECT_EQ(answers.size(), 2);
  EXPECT_NE(std::ranges::find(answers, a), answers.end());
  EXPECT_EQ(std::ranges::find(answers, b), answers.end());
  EXPECT_NE(std::ranges::find(answers, c), answers.end());

  const std::array newlyBlocked{c};
  engine.insert(Fact{.predicate = blocked, .arguments = newlyBlocked});

  EXPECT_FALSE(engine.contains(Fact{
      .predicate = reachable,
      .arguments = newlyBlocked,
  }));
}

TEST(LogicEngine, MatchesReachabilityComplementForEveryThreeNodeGraph) {
  constexpr std::size_t nodeCount = 3;
  constexpr std::size_t possibleEdgeCount = nodeCount * (nodeCount - 1);
  constexpr std::size_t graphCount = std::size_t{1} << possibleEdgeCount;

  for (std::size_t graph = 0; graph < graphCount; ++graph) {
    SCOPED_TRACE(testing::Message{} << "graph=" << graph);
    Engine engine;
    const std::array nodes{
        engine.constant(),
        engine.constant(),
        engine.constant(),
    };
    const auto node = engine.predicate(1);
    const auto edge = engine.predicate(2);
    const auto path = engine.predicate(2);
    const auto unreachable = engine.predicate(2);
    bool expectedPath[nodeCount][nodeCount]{};

    for (const Constant value : nodes) {
      const std::array arguments{value};
      engine.insert(Fact{.predicate = node, .arguments = arguments});
    }

    std::size_t edgeIndex = 0;
    for (std::size_t from = 0; from < nodeCount; ++from) {
      for (std::size_t to = 0; to < nodeCount; ++to) {
        if (from == to) {
          continue;
        }
        if ((graph & (std::size_t{1} << edgeIndex)) != 0) {
          const std::array arguments{nodes[from], nodes[to]};
          engine.insert(Fact{.predicate = edge, .arguments = arguments});
          expectedPath[from][to] = true;
        }
        ++edgeIndex;
      }
    }

    for (std::size_t middle = 0; middle < nodeCount; ++middle) {
      for (std::size_t from = 0; from < nodeCount; ++from) {
        for (std::size_t to = 0; to < nodeCount; ++to) {
          expectedPath[from][to] |=
              expectedPath[from][middle] && expectedPath[middle][to];
        }
      }
    }

    const Term baseFrom{engine.variable()};
    const Term baseTo{engine.variable()};
    const std::array<Term, 2> basePair{baseFrom, baseTo};
    const std::array baseBody{
        Atom{.predicate = edge, .arguments = basePair},
    };
    engine.rule(Rule{
        .head = Atom{.predicate = path, .arguments = basePair},
        .body = baseBody,
    });

    const Term from{engine.variable()};
    const Term middle{engine.variable()};
    const Term to{engine.variable()};
    const std::array<Term, 2> firstHalf{from, middle};
    const std::array<Term, 2> secondHalf{middle, to};
    const std::array<Term, 2> endpoints{from, to};
    const std::array recursiveBody{
        Atom{.predicate = edge, .arguments = firstHalf},
        Atom{.predicate = path, .arguments = secondHalf},
    };
    engine.rule(Rule{
        .head = Atom{.predicate = path, .arguments = endpoints},
        .body = recursiveBody,
    });

    const std::array<Term, 1> fromNode{from};
    const std::array<Term, 1> toNode{to};
    const std::array candidateBody{
        Atom{.predicate = node, .arguments = fromNode},
        Atom{.predicate = node, .arguments = toNode},
    };
    const std::array negativeBody{
        Atom{.predicate = path, .arguments = endpoints},
    };
    engine.rule(Rule{
        .head = Atom{.predicate = unreachable, .arguments = endpoints},
        .body = candidateBody,
        .negativeBody = negativeBody,
    });

    for (std::size_t fromIndex = 0; fromIndex < nodeCount; ++fromIndex) {
      for (std::size_t toIndex = 0; toIndex < nodeCount; ++toIndex) {
        SCOPED_TRACE(testing::Message{} << "from=" << fromIndex
                                        << ", to=" << toIndex);
        const std::array arguments{nodes[fromIndex], nodes[toIndex]};
        EXPECT_EQ(engine.contains(Fact{
                      .predicate = unreachable,
                      .arguments = arguments,
                  }),
                  !expectedPath[fromIndex][toIndex]);
      }
    }
  }
}

TEST(LogicEngine, PreservesPositiveProofsWhenNegatedProofsRetract) {
  Engine engine;
  const Constant pinnedValue = engine.constant();
  const Constant ordinaryValue = engine.constant();
  const auto item = engine.predicate(1);
  const auto pinned = engine.predicate(1);
  const auto hidden = engine.predicate(1);
  const auto visible = engine.predicate(1);

  for (const Constant value : {pinnedValue, ordinaryValue}) {
    const std::array arguments{value};
    engine.insert(Fact{.predicate = item, .arguments = arguments});
  }
  const std::array pinnedArguments{pinnedValue};
  engine.insert(Fact{.predicate = pinned, .arguments = pinnedArguments});

  const Term value{engine.variable()};
  const std::array<Term, 1> arguments{value};
  const std::array pinnedBody{
      Atom{.predicate = pinned, .arguments = arguments},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = visible, .arguments = arguments},
      .body = pinnedBody,
  });
  const std::array itemBody{
      Atom{.predicate = item, .arguments = arguments},
  };
  const std::array negativeBody{
      Atom{.predicate = hidden, .arguments = arguments},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = visible, .arguments = arguments},
      .body = itemBody,
      .negativeBody = negativeBody,
  });

  const std::array ordinaryArguments{ordinaryValue};
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = visible,
      .arguments = pinnedArguments,
  }));
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = visible,
      .arguments = ordinaryArguments,
  }));

  engine.insert(Fact{.predicate = hidden, .arguments = pinnedArguments});
  engine.insert(Fact{.predicate = hidden, .arguments = ordinaryArguments});

  EXPECT_TRUE(engine.contains(Fact{
      .predicate = visible,
      .arguments = pinnedArguments,
  }));
  EXPECT_FALSE(engine.contains(Fact{
      .predicate = visible,
      .arguments = ordinaryArguments,
  }));
}

TEST(LogicEngine, UsesZeroArityNegationAsAGlobalCondition) {
  Engine engine;
  const Constant first = engine.constant();
  const Constant second = engine.constant();
  const auto item = engine.predicate(1);
  const auto paused = engine.predicate(0);
  const auto schedulable = engine.predicate(1);

  for (const Constant value : {first, second}) {
    const std::array arguments{value};
    engine.insert(Fact{.predicate = item, .arguments = arguments});
  }

  const Term value{engine.variable()};
  const std::array<Term, 1> arguments{value};
  const std::array<Term, 0> noArguments{};
  const std::array body{
      Atom{.predicate = item, .arguments = arguments},
  };
  const std::array negativeBody{
      Atom{.predicate = paused, .arguments = noArguments},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = schedulable, .arguments = arguments},
      .body = body,
      .negativeBody = negativeBody,
  });

  const std::array firstArguments{first};
  const std::array secondArguments{second};
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = schedulable,
      .arguments = firstArguments,
  }));
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = schedulable,
      .arguments = secondArguments,
  }));

  const std::array<Constant, 0> noConstants{};
  engine.insert(Fact{.predicate = paused, .arguments = noConstants});

  EXPECT_FALSE(engine.contains(Fact{
      .predicate = schedulable,
      .arguments = firstArguments,
  }));
  EXPECT_FALSE(engine.contains(Fact{
      .predicate = schedulable,
      .arguments = secondArguments,
  }));
}

TEST(LogicEngine, SharesMaterializationAcrossDifferentQueryPatterns) {
  Engine engine;
  const Constant first = engine.constant();
  const Constant second = engine.constant();
  const auto source = engine.predicate(1);
  const auto derived = engine.predicate(1);

  for (const Constant value : {first, second}) {
    const std::array arguments{value};
    engine.insert(Fact{.predicate = source, .arguments = arguments});
  }

  const Term value{engine.variable()};
  const std::array<Term, 1> arguments{value};
  const std::array body{
      Atom{.predicate = source, .arguments = arguments},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = derived, .arguments = arguments},
      .body = body,
  });

  const std::array firstArguments{first};
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = derived,
      .arguments = firstArguments,
  }));
  const std::size_t materializations = engine.tableCacheSize();

  const std::array secondArguments{second};
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = derived,
      .arguments = secondArguments,
  }));
  EXPECT_EQ(engine.tableCacheSize(), materializations);
  EXPECT_EQ(materializations, 1);
}

TEST(LogicEngine, SemiNaiveEvaluationHandlesNonlinearRecursion) {
  Engine engine;
  const Constant a = engine.constant();
  const Constant b = engine.constant();
  const Constant c = engine.constant();
  const Constant d = engine.constant();
  const auto edge = engine.predicate(2);
  const auto path = engine.predicate(2);

  for (const std::array arguments : {
           std::array{a, b},
           std::array{b, c},
           std::array{c, d},
           std::array{d, a},
       }) {
    engine.insert(Fact{.predicate = edge, .arguments = arguments});
  }

  const Term baseFrom{engine.variable()};
  const Term baseTo{engine.variable()};
  const std::array<Term, 2> baseArguments{baseFrom, baseTo};
  const std::array baseBody{
      Atom{.predicate = edge, .arguments = baseArguments},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = path, .arguments = baseArguments},
      .body = baseBody,
  });

  const Term from{engine.variable()};
  const Term middle{engine.variable()};
  const Term to{engine.variable()};
  const std::array<Term, 2> firstHalf{from, middle};
  const std::array<Term, 2> secondHalf{middle, to};
  const std::array<Term, 2> complete{from, to};
  const std::array recursiveBody{
      Atom{.predicate = path, .arguments = firstHalf},
      Atom{.predicate = path, .arguments = secondHalf},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = path, .arguments = complete},
      .body = recursiveBody,
  });

  const std::array transitivePath{a, d};
  EXPECT_TRUE(engine.contains(Fact{
      .predicate = path,
      .arguments = transitivePath,
  }));

  const auto queryFrom = engine.variable();
  const auto queryTo = engine.variable();
  std::size_t pathCount = 0;
  for ([[maybe_unused]] const Substitution substitution : engine.query(Atom{
           .predicate = path,
           .arguments = std::array<Term, 2>{Term{queryFrom}, Term{queryTo}},
       })) {
    ++pathCount;
  }
  EXPECT_EQ(pathCount, 16);
}

TEST(LogicEngine, EvictedTablesAreRecomputed) {
  Engine engine;
  engine.setTableCacheLimit(0);

  const Constant alex = engine.constant();
  const auto source = engine.predicate(1);
  const auto person = engine.predicate(1);
  const std::array arguments{alex};
  engine.insert(Fact{
      .predicate = source,
      .arguments = arguments,
  });

  const Term value{engine.variable()};
  const std::array<Term, 1> ruleArguments{value};
  const std::array body{
      Atom{.predicate = source, .arguments = ruleArguments},
  };
  engine.rule(Rule{
      .head = Atom{.predicate = person, .arguments = ruleArguments},
      .body = body,
  });

  EXPECT_TRUE(engine.contains(Fact{
      .predicate = person,
      .arguments = arguments,
  }));
  EXPECT_EQ(engine.tableCacheUsage(), 0);
  EXPECT_EQ(engine.tableCacheSize(), 0);

  EXPECT_TRUE(engine.contains(Fact{
      .predicate = person,
      .arguments = arguments,
  }));
  EXPECT_EQ(engine.tableCacheUsage(), 0);
  EXPECT_EQ(engine.tableCacheSize(), 0);
}

} // namespace
