#include "strobe/core/logic/engine.hpp"

#include <array>
#include <gtest/gtest.h>

namespace {

using strobe::logic::Atom;
using strobe::logic::Constant;
using strobe::logic::Engine;
using strobe::logic::Fact;
using strobe::logic::Rule;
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

} // namespace
