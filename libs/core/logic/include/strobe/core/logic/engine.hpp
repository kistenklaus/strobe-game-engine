#pragma once

#include "strobe/core/containers/inplace_vector.hpp"
#include "strobe/core/containers/linear_map.hpp"
#include "strobe/core/containers/vector.hpp"
#include "strobe/core/logic/config.hpp"
#include "strobe/core/logic/constant.hpp"
#include "strobe/core/logic/fact.hpp"
#include "strobe/core/logic/predicate.hpp"
#include "strobe/core/logic/rule.hpp"
#include "strobe/core/logic/substitution.hpp"
#include "strobe/core/logic/term.hpp"
#include "strobe/core/logic/variable.hpp"
#include "strobe/core/memory/allocator_traits.hpp"
#include "strobe/core/memory/mallocator.hpp"
#include <algorithm>
#include <generator>
#include <optional>
#include <type_traits>

namespace strobe::logic {

template <Allocator A = Mallocator> class Engine {
public:
  using allocator = std::remove_cvref_t<A>;
  using allocator_traits = AllocatorTraits<allocator>;

  explicit Engine(const allocator &alloc = {}) noexcept
      : m_alloc(alloc), m_predicateInfos(alloc), m_rules(alloc) {}

  [[nodiscard]] Constant constant() noexcept {
    return detail::make_constant(m_nextConstant++);
  }

  [[nodiscard]] Predicate predicate(uint32_t arity) noexcept {
    uint64_t id = uint64_t{m_predicateInfos.size()};
    m_predicateInfos.push_back(PredicateInfo{
        .arity = arity,
        .assertions = Vector<PredicateFact, allocator>{m_alloc},
        .relatedRules = Vector<uint64_t, allocator>{m_alloc},
    });
    return detail::make_predicate(id);
  }

  [[nodiscard]] Variable variable() noexcept {
    return detail::make_variable(m_nextVariable++);
  }

  void rule(Rule rule) {
    assert(isValid(rule));

    Vector<Term, allocator> headArgs{rule.head.arguments, m_alloc};

    Vector<AtomInfo, allocator> body{m_alloc};
    body.reserve(rule.body.size());
    for (const Atom &atom : rule.body) {
      Vector<Term, allocator> args{atom.arguments, m_alloc};
      body.push_back(AtomInfo{
          .predicate = atom.predicate,
          .arguments = std::move(args),
      });
    }

    m_predicateInfos[detail::get_id(rule.head.predicate)]
        .relatedRules.push_back(m_rules.size());

    m_rules.push_back(RuleInfo{
        .head =
            AtomInfo{
                .predicate = rule.head.predicate,
                .arguments = std::move(headArgs),
            },
        .body = std::move(body),
    });
  }

  void insert(Fact fact) {
    assert(isValid(fact));

    const uint64_t predicate = detail::get_id(fact.predicate);
    PredicateInfo &predicateInfo = m_predicateInfos[predicate];

    const bool exists = std::ranges::any_of(
        predicateInfo.assertions, [&](const PredicateFact &pfact) {
          return std::ranges::equal(pfact.arguments, fact.arguments);
        });
    if (exists) {
      return;
    }
    PredicateFact pfact{
        .arguments = Vector<Constant, allocator>{m_alloc},
    };
    pfact.arguments.reserve(fact.arguments.size());
    for (const auto &arg : fact.arguments) {
      pfact.arguments.push_back(arg);
    }
    predicateInfo.assertions.emplace_back(std::move(pfact));
  }

  bool contains(Fact fact) {
    assert(isValid(fact));

    const uint64_t variableCount = m_nextVariable;

    // Construct goal and initial binding.
    GoalInfo goal{
        .predicate = fact.predicate,
        .arguments = Vector<Term, allocator>{m_alloc},
    };
    goal.arguments.reserve(fact.arguments.size());
    for (const Constant constant : fact.arguments) {
      goal.arguments.emplace_back(constant);
    }
    Binding binding{
        .bindings = LinearMap<Variable, Term, allocator>{m_alloc},
    };

    bool found = false;

    for (const Binding &result : prove_goal(goal, std::move(binding))) {
      (void)result;
      found = true;
      break;
    }

    m_nextVariable = variableCount;
    return found;
  }

private:
  struct PredicateFact {
    Vector<Constant, allocator> arguments;
  };

  struct PredicateInfo {
    uint32_t arity;
    Vector<PredicateFact, allocator> assertions;

    // rules which reference this predicate in their head.
    Vector<uint64_t, allocator> relatedRules;
  };
  struct AtomInfo {
    Predicate predicate;
    Vector<Term, allocator> arguments;
  };
  struct RuleInfo {
    AtomInfo head;
    Vector<AtomInfo, allocator> body;
  };

  struct GoalInfo {
    Predicate predicate;
    Vector<Term, allocator> arguments;
  };

  struct Binding {
    LinearMap<Variable, Term, allocator> bindings;
  };

private: // #### Tabling
  struct TablingKey {
    Predicate predicate;
    Vector<Term, allocator> arguments;

    [[nodiscard]] friend bool operator==(const TablingKey &lhs,
                                         const TablingKey &rhs) noexcept {
      return lhs.predicate == rhs.predicate &&
             std::ranges::equal(lhs.arguments, rhs.arguments);
    }
    [[nodiscard]] friend bool operator!=(const TablingKey &lhs,
                                         const TablingKey &rhs) noexcept {
      return !(lhs == rhs);
    }
  };

  enum class TableState {
    New,
    Evaluating,
    Complete,
  };

  struct Table {
    TableState state;
    Vector<PredicateFact, allocator> answers;
  };

  class Tabling {
  public:
    explicit Tabling(const allocator &alloc)
        : m_alloc(alloc), m_infiniteCache(alloc) {}

    [[nodiscard]] Table *find(const TablingKey &key) {
      const auto it = m_infiniteCache.find(key);
      if (it == m_infiniteCache.end())
        return nullptr;
      return &(*it).second;
    }

    [[nodiscard]] std::pair<Table &, bool> getOrCreate(const TablingKey &key) {
      auto [it, inserted] = m_infiniteCache.try_emplace(
          key, Table{
                   .state = TableState::New,
                   .answers = Vector<PredicateFact, allocator>{m_alloc},
               });
      return {(*it).second, inserted};
    }

    [[nodiscard]] bool insertAnswer(const TablingKey &key,
                                    span<const Constant> arguments) {
      Table *table = find(key);
      assert(table);

      for (const PredicateFact &answer : table->answers) {
        if (std::ranges::equal(answer.arguments, arguments))
          return false;
      }

      table->answers.push_back(PredicateFact{
          .arguments = Vector<Constant, allocator>{arguments, m_alloc},
      });
      return true;
    }

    void setState(const TablingKey &key, TableState state) {
      Table *table = find(key);
      assert(table);
      table->state = state;
    }

  private:
    [[no_unique_address]] allocator m_alloc;
    LinearMap<TablingKey, Table, allocator> m_infiniteCache;
  };

private: // #### Solver
  [[nodiscard]] Term resolve(Term term, const Binding &binding) {
    while (term.isVariable()) {
      const auto it = binding.bindings.find(term.variable());
      if (it == binding.bindings.end()) {
        break;
      }
      term = (*it).second;
    }
    return term;
  }

  ///  Checks is two expressions can be unified with by binding variables
  ///  example lhs = [alex, X] rhs = [Y, bob] A valid binding is Y = alex and X
  ///  = bob. NOTE: if this function returns true, only then is the binding
  ///  argument modified to include the new variable bindings.
  [[nodiscard]] bool unify_arguments(span<const Term> lhs, span<const Term> rhs,
                                     Binding &binding) {
    assert(lhs.size() == rhs.size());
    const uint32_t arity = lhs.size();
    const size_t initialSize = binding.bindings.size();

    for (uint32_t i = 0; i < arity; ++i) {
      const Term a = resolve(lhs[i], binding);
      const Term b = resolve(rhs[i], binding);

      if (a.isConstant() && b.isConstant()) {
        if (a.constant() != b.constant()) {
          while (binding.bindings.size() > initialSize) {
            const Variable last =
                binding.bindings.keys()[binding.bindings.size() - 1];
            binding.bindings.erase(last);
          }
          return false;
        }
        continue;
      }

      if (a.isVariable() && b.isVariable() && a.variable() == b.variable()) {
        continue;
      }

      if (a.isVariable()) {
        binding.bindings.try_emplace(a.variable(), b);
      } else {
        binding.bindings.try_emplace(b.variable(), a);
      }
    }

    return true;
  }

  [[nodiscard]] Term
  freshen_term(Term term, LinearMap<Variable, Variable, allocator> &map) {
    if (term.isConstant()) {
      return term;
    }
    const Variable original = term.variable();
    const auto it = map.find(original);
    if (it != map.end()) {
      return Term{(*it).second};
    }
    const Variable fresh = variable();
    map.try_emplace(original, fresh);
    return Term{fresh};
  }

  [[nodiscard]] RuleInfo freshen_rule(const RuleInfo &rule) {
    LinearMap<Variable, Variable, allocator> map{m_alloc};
    RuleInfo fresh{
        .head =
            AtomInfo{
                .predicate = rule.head.predicate,
                .arguments = Vector<Term, allocator>{m_alloc},
            },
        .body = Vector<AtomInfo, allocator>{m_alloc},
    };

    fresh.head.arguments.reserve(rule.head.arguments.size());
    for (const Term &term : rule.head.arguments) {
      fresh.head.arguments.push_back(freshen_term(term, map));
    }

    fresh.body.reserve(rule.body.size());
    for (const AtomInfo &atom : rule.body) {
      AtomInfo copy{
          .predicate = atom.predicate,
          .arguments = Vector<Term, allocator>{m_alloc},
      };

      copy.arguments.reserve(atom.arguments.size());
      for (const Term &term : atom.arguments) {
        copy.arguments.push_back(freshen_term(term, map));
      }

      fresh.body.push_back(std::move(copy));
    }
    return fresh;
  }

  std::generator<Binding> prove_body(span<const AtomInfo> atoms,
                                     Binding binding) {
    if (atoms.empty()) {
      co_yield std::move(binding);
      co_return;
    }
    const auto &atom = atoms.front();
    GoalInfo goal{
        .predicate = atom.predicate,
        .arguments = Vector<Term, allocator>{atom.arguments, m_alloc},
    };
    for (Binding next : prove_goal(goal, binding)) {
      for (Binding result : prove_body(atoms.subspan(1), std::move(next))) {
        co_yield std::move(result);
      }
    }
  }

  std::generator<Binding> prove_goal(const GoalInfo &goal, Binding binding) {
    const uint64_t predicate = detail::get_id(goal.predicate);
    const auto &predicateInfo = m_predicateInfos[predicate];

    // 1. Try asserted facts.
    for (const PredicateFact &assertion : predicateInfo.assertions) {
      InplaceVector<Term, detail::MAX_ARITY> arguments;
      for (Constant constant : assertion.arguments) {
        arguments.emplace_back(constant);
      }

      Binding next = binding;
      if (unify_arguments(goal.arguments, arguments, next)) {
        co_yield std::move(next);
      }
    }

    // 2. Try rules.
    for (const uint64_t ruleId : predicateInfo.relatedRules) {
      const RuleInfo &rule = m_rules[ruleId];

      RuleInfo fresh = freshen_rule(rule);
      Binding next = binding;
      if (!unify_arguments(goal.arguments, fresh.head.arguments, next)) {
        continue;
      }

      for (Binding result : prove_body(fresh.body, std::move(next))) {
        co_yield std::move(result);
      }
    }
  }

private: // ### Validation
  [[maybe_unused]] bool isValid(Predicate predicate) const noexcept {
    return detail::get_id(predicate) < m_predicateInfos.size();
  }
  [[maybe_unused]] bool isValid(Atom atom) const noexcept {
    return isValid(atom.predicate) &&
           m_predicateInfos[detail::get_id(atom.predicate)].arity ==
               atom.arguments.size();
  }
  [[nodiscard]] bool isValid(Fact fact) const noexcept {
    const uint64_t id = detail::get_id(fact.predicate);
    return id < m_predicateInfos.size() &&
           m_predicateInfos[id].arity == fact.arguments.size();
  }
  [[nodiscard]] bool isValid(Rule rule) const noexcept {
    const bool atomsOk =
        isValid(rule.head) &&
        std::ranges::all_of(rule.body, [this](const Atom &atom) noexcept {
          return isValid(atom);
        });
    if (!atomsOk) {
      return false;
    }

    for (const Term &term : rule.head.arguments) {
      if (!term.isVariable()) {
        continue;
      }
      const bool found = std::ranges::any_of(rule.body, [&](const Atom &atom) {
        return std::ranges::any_of(
            atom.arguments, [&](const Term &arg) noexcept {
              return arg.isVariable() && arg.variable() == term.variable();
            });
      });
      if (!found)
        return false;
    }
    return true;
  }

private:
  uint64_t m_nextConstant = 0;
  uint64_t m_nextVariable = 0;
  [[no_unique_address]] allocator m_alloc;
  Vector<PredicateInfo, allocator> m_predicateInfos;
  Vector<RuleInfo, allocator> m_rules;
};

} // namespace strobe::logic
