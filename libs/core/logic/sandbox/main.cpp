#include "strobe/core/logic/engine.hpp"

using namespace strobe;

int main() {

  logic::Engine engine;

  auto alex = engine.constant();
  auto bob = engine.constant();
  auto mary = engine.constant();

  auto parent = engine.predicate(2);
  auto respect = engine.predicate(2);

  engine.insert(logic::Fact{
      .predicate = parent,
      .arguments = std::initializer_list{alex, bob},
  });

  engine.insert(logic::Fact{
      .predicate = parent,
      .arguments = std::initializer_list{bob, mary},
  });

  {
    logic::Term x{engine.variable()};
    logic::Term y{engine.variable()};

    std::vector<logic::Term> xy = {x, y};

    std::vector<logic::Atom> body;
    body.push_back(logic::Atom{
        .predicate = parent,
        .arguments = xy,
    });
    engine.rule(logic::Rule{
        .head =
            logic::Atom{
                .predicate = respect,
                .arguments = xy,
            },
        .body = body,
    });
  }
  {
    std::vector<logic::Constant> args = {alex, bob};
    bool result = engine.contains(logic::Fact{
        .predicate = respect,
        .arguments = args,
    });
    fmt::println("respect(alex, bob) = {}", result);
  }

  {

    std::vector<logic::Constant> args = {bob, mary};
    bool result = engine.contains(logic::Fact{
        .predicate = respect,
        .arguments = args,
    });
    fmt::println("respect(bob, marry) = {}", result);
  }

  {
    std::vector<logic::Constant> args = {alex, mary};
    bool result = engine.contains(logic::Fact{
        .predicate = respect,
        .arguments = args,
    });
    fmt::println("respect(alex, marry) = {}", result);
  }

  {
    logic::Term a{engine.variable()};
    logic::Term b{engine.variable()};
    logic::Term c{engine.variable()};

    std::vector<logic::Term> ab = {a, b};
    std::vector<logic::Term> bc = {b, c};

    std::vector<logic::Term> ac = {a, c};

    std::vector<logic::Atom> body;
    body.push_back(logic::Atom{
        .predicate = respect,
        .arguments = ab,
    });
    body.push_back(logic::Atom{
        .predicate = respect,
        .arguments = bc,
    });
    engine.rule(logic::Rule{
        .head =
            logic::Atom{
                .predicate = respect,
                .arguments = ac,
            },
        .body = body,
    });
    fmt::println("added rule");
  }

  {
    std::vector<logic::Constant> args = {alex, mary};
    bool result = engine.contains(logic::Fact{
        // <- stalls and then segfaults here.
        .predicate = respect,
        .arguments = args,
    });
    fmt::println("respect(alex, marry) = {}", result);
  }
}
