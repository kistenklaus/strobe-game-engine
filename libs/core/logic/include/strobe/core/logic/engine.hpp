#pragma once

#include "strobe/core/containers/bitvec.hpp"
#include "strobe/core/containers/hash_map.hpp"
#include "strobe/core/containers/inplace_vector.hpp"
#include "strobe/core/containers/small_vector.hpp"
#include "strobe/core/containers/vector.hpp"
#include "strobe/core/logic/atom.hpp"
#include "strobe/core/logic/fact.hpp"
#include "strobe/core/logic/rule.hpp"
#include "strobe/core/logic/substitution.hpp"
#include "strobe/core/memory/allocator_traits.hpp"
#include "strobe/core/memory/mallocator.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <generator>
#include <limits>
#include <ranges>
#include <type_traits>
#include <utility>

namespace strobe::logic {

/**
 * \brief Stores stratified Datalog facts and rules and evaluates tabled
 * queries.
 * \code{.cpp}
 * template<Allocator A = Mallocator>
 * class Engine;
 * \endcode
 *
 * Materialized predicate relations persist across queries. Knowledge-base
 * updates invalidate derived relations, which are recomputed on demand. Cache
 * eviction affects performance only; facts and rules remain stored by the
 * engine.
 *
 * \attention 1. The engine is single-threaded.
 * \attention 2. Do not modify the engine while iterating a query generator.
 */
template <Allocator A = Mallocator> class Engine {
  using AtomArguments = InplaceVector<Term, detail::MAX_ARITY>;

public:
  using allocator = std::remove_cvref_t<A>;
  using allocator_traits = AllocatorTraits<allocator>;
  static constexpr std::size_t defaultTableCacheLimit = 1024 * 1024 * 1024;

  explicit Engine(const allocator &alloc = {},
                  std::size_t tableCacheLimit = defaultTableCacheLimit) noexcept
      : m_alloc(alloc), m_predicateInfos(alloc), m_rules(alloc),
        m_partialOrderClosures(alloc), m_tableCacheLimit(tableCacheLimit) {}

  [[nodiscard]] Constant constant() noexcept {
    assert(!m_evaluating);
    return detail::make_constant(m_nextConstant++);
  }

  [[nodiscard]] Predicate predicate(uint32_t arity) noexcept {
    assert(!m_evaluating);
    assert(arity <= detail::MAX_ARITY);
    const uint64_t id = uint64_t{m_predicateInfos.size()};
    m_predicateInfos.push_back(PredicateInfo{
        .arity = arity,
        .stratum = 0,
        .dependsOnNegation = false,
        .assertions = Relation{m_alloc, true, arity},
        .materialized = Relation{m_alloc, true, arity},
        .materializedValid = false,
        .lastAccess = 0,
        .relatedRules = Vector<uint64_t, allocator>{m_alloc},
        .virtualSelection = BitVector<uint64_t, allocator>{0, m_alloc},
    });
    m_partialOrderClosures.emplace_back(m_alloc);
    return detail::make_predicate(id);
  }

  /**
   * \brief Creates a binary predicate whose facts are transitively closed.
   * \code{.cpp}
   * Predicate partial_order();
   * \endcode
   *
   * Facts and rule-derived pairs added to the predicate form its generating
   * relation. The predicate additionally derives every pair reachable through
   * that relation.
   *
   * \return A binary predicate representing the transitive closure.
   * \attention 1. The generating relation must describe a strict acyclic
   * relation.
   */
  [[nodiscard]] Predicate partial_order() {
    const Predicate order = predicate(2);
    PredicateInfo &orderInfo = m_predicateInfos[detail::get_id(order)];
    orderInfo.declaredKind = PredicateKind::partialOrder;
    orderInfo.kind = PredicateKind::partialOrder;
    const Term before{make_variable()};
    const Term middle{make_variable()};
    const Term after{make_variable()};
    const std::array<Term, 2> beforeAfter{before, after};
    const std::array<Term, 2> beforeMiddle{before, middle};
    const std::array<Term, 2> middleAfter{middle, after};
    const std::array body{
        Atom{.predicate = order, .arguments = beforeMiddle},
        Atom{.predicate = order, .arguments = middleAfter},
    };
    rule(Rule{
        .head = Atom{.predicate = order, .arguments = beforeAfter},
        .body = body,
    });
    return order;
  }

  /**
   * \brief Creates the cover relation of a partial order.
   * \code{.cpp}
   * Predicate cover(Predicate order);
   * \endcode
   *
   * A pair is in the cover relation when it is ordered and no third element
   * is strictly between its endpoints.
   *
   * \param order A transitively closed binary predicate.
   * \return A binary predicate containing the cover pairs of \p order.
   */
  [[nodiscard]] Predicate cover(Predicate order) {
    assert(isValid(order));
    assert(m_predicateInfos[detail::get_id(order)].arity == 2);

    const Predicate result = predicate(2);
    if (m_predicateInfos[detail::get_id(order)].kind ==
        PredicateKind::partialOrder) {
      PredicateInfo &resultInfo = m_predicateInfos[detail::get_id(result)];
      resultInfo.declaredKind = PredicateKind::cover;
      resultInfo.kind = PredicateKind::cover;
      resultInfo.declaredPrimarySource = detail::get_id(order);
      resultInfo.primarySource = detail::get_id(order);
      const bool stratified = recompute_strata();
      assert(stratified);
      (void)stratified;
      return result;
    }

    const Predicate hasMiddle = predicate(2);
    const Term before{make_variable()};
    const Term middle{make_variable()};
    const Term after{make_variable()};
    const std::array<Term, 2> beforeAfter{before, after};
    const std::array<Term, 2> beforeMiddle{before, middle};
    const std::array<Term, 2> middleAfter{middle, after};
    const std::array betweenBody{
        Atom{.predicate = order, .arguments = beforeMiddle},
        Atom{.predicate = order, .arguments = middleAfter},
    };
    rule(Rule{
        .head = Atom{.predicate = hasMiddle, .arguments = beforeAfter},
        .body = betweenBody,
    });

    const std::array coverBody{
        Atom{.predicate = order, .arguments = beforeAfter},
    };
    const std::array coverNegativeBody{
        Atom{.predicate = hasMiddle, .arguments = beforeAfter},
    };
    rule(Rule{
        .head = Atom{.predicate = result, .arguments = beforeAfter},
        .body = coverBody,
        .negativeBody = coverNegativeBody,
    });
    return result;
  }

  /**
   * \brief Creates the unambiguous cover relation of a partial order.
   * \code{.cpp}
   * Predicate unique_cover(Predicate order, Predicate comparabilityOrder);
   * \endcode
   *
   * A cover pair is included when no other cover successor of its first
   * endpoint is comparable with its second endpoint and no other cover
   * predecessor of its second endpoint is comparable with its first endpoint.
   *
   * \param order A transitively closed binary predicate whose cover is
   * filtered.
   * \param comparabilityOrder A transitively closed binary predicate defining
   * comparability in either direction.
   * \return A binary predicate containing the unambiguous cover pairs.
   */
  [[nodiscard]] Predicate unique_cover(Predicate order,
                                       Predicate comparabilityOrder) {
    assert(isValid(order));
    assert(isValid(comparabilityOrder));
    assert(m_predicateInfos[detail::get_id(order)].arity == 2);
    assert(m_predicateInfos[detail::get_id(comparabilityOrder)].arity == 2);

    const Predicate result = predicate(2);
    if (m_predicateInfos[detail::get_id(order)].kind ==
            PredicateKind::partialOrder &&
        m_predicateInfos[detail::get_id(comparabilityOrder)].kind ==
            PredicateKind::partialOrder) {
      PredicateInfo &resultInfo = m_predicateInfos[detail::get_id(result)];
      resultInfo.declaredKind = PredicateKind::uniqueCover;
      resultInfo.kind = PredicateKind::uniqueCover;
      resultInfo.declaredPrimarySource = detail::get_id(order);
      resultInfo.declaredSecondarySource = detail::get_id(comparabilityOrder);
      resultInfo.primarySource = detail::get_id(order);
      resultInfo.secondarySource = detail::get_id(comparabilityOrder);
      const bool stratified = recompute_strata();
      assert(stratified);
      (void)stratified;
      return result;
    }

    const Predicate immediate = cover(order);
    const Predicate comparable = predicate(2);
    const Predicate otherSuccessor = predicate(2);
    const Predicate otherPredecessor = predicate(2);
    const Term before{make_variable()};
    const Term after{make_variable()};
    const Term other{make_variable()};
    const std::array<Term, 2> beforeAfter{before, after};
    const std::array<Term, 2> afterBefore{after, before};
    const std::array<Term, 2> beforeOther{before, other};
    const std::array<Term, 2> afterOther{after, other};
    const std::array<Term, 2> otherAfter{other, after};

    const std::array comparableForward{
        Atom{.predicate = comparabilityOrder, .arguments = beforeAfter}};
    rule(Rule{
        .head = Atom{.predicate = comparable, .arguments = beforeAfter},
        .body = comparableForward,
    });
    const std::array comparableReverse{
        Atom{.predicate = comparabilityOrder, .arguments = afterBefore}};
    rule(Rule{
        .head = Atom{.predicate = comparable, .arguments = beforeAfter},
        .body = comparableReverse,
    });

    const std::array successorBody{
        Atom{.predicate = immediate, .arguments = beforeOther},
        Atom{.predicate = comparable, .arguments = afterOther},
    };
    rule(Rule{
        .head = Atom{.predicate = otherSuccessor, .arguments = beforeAfter},
        .body = successorBody,
    });
    const std::array predecessorBody{
        Atom{.predicate = immediate, .arguments = otherAfter},
        Atom{.predicate = comparable, .arguments = beforeOther},
    };
    rule(Rule{
        .head = Atom{.predicate = otherPredecessor, .arguments = beforeAfter},
        .body = predecessorBody,
    });

    const std::array resultBody{
        Atom{.predicate = immediate, .arguments = beforeAfter}};
    const std::array resultNegativeBody{
        Atom{.predicate = otherSuccessor, .arguments = beforeAfter},
        Atom{.predicate = otherPredecessor, .arguments = beforeAfter},
    };
    rule(Rule{
        .head = Atom{.predicate = result, .arguments = beforeAfter},
        .body = resultBody,
        .negativeBody = resultNegativeBody,
    });
    return result;
  }

  /**
   * \brief Creates the strict-between relation of a partial order.
   * \code{.cpp}
   * Predicate between(Predicate order);
   * \endcode
   *
   * The result contains \c (before,middle,after) exactly when \c before is
   * ordered before \c middle and \c middle is ordered before \c after.
   *
   * \param order A transitively closed binary predicate.
   * \return A ternary predicate describing elements strictly between ordered
   * endpoints.
   */
  [[nodiscard]] Predicate between(Predicate order) {
    assert(isValid(order));
    assert(m_predicateInfos[detail::get_id(order)].arity == 2);

    const Predicate result = predicate(3);
    PredicateInfo &resultInfo = m_predicateInfos[detail::get_id(result)];
    resultInfo.declaredKind = PredicateKind::between;
    resultInfo.kind = PredicateKind::between;
    resultInfo.declaredPrimarySource = detail::get_id(order);
    resultInfo.primarySource = detail::get_id(order);
    const Term before{make_variable()};
    const Term middle{make_variable()};
    const Term after{make_variable()};
    const std::array<Term, 3> resultArguments{before, middle, after};
    const std::array<Term, 2> beforeMiddle{before, middle};
    const std::array<Term, 2> middleAfter{middle, after};
    const std::array body{
        Atom{.predicate = order, .arguments = beforeMiddle},
        Atom{.predicate = order, .arguments = middleAfter},
    };
    rule(Rule{
        .head = Atom{.predicate = result, .arguments = resultArguments},
        .body = body,
    });
    return result;
  }

  /**
   * \brief Creates a relation for intervals containing selected elements.
   * \code{.cpp}
   * Predicate interval_intersects(Predicate order, Predicate elements);
   * \endcode
   *
   * The result contains \c (before,after) when an element selected by
   * \p elements is strictly between the endpoints according to \p order.
   *
   * \param order A transitively closed binary predicate.
   * \param elements A unary predicate selecting interval elements.
   * \return A binary predicate describing intersected open intervals.
   */
  [[nodiscard]] Predicate interval_intersects(Predicate order,
                                              Predicate elements) {
    assert(isValid(order));
    assert(isValid(elements));
    assert(m_predicateInfos[detail::get_id(order)].arity == 2);
    assert(m_predicateInfos[detail::get_id(elements)].arity == 1);

    const Predicate result = predicate(2);
    if (m_predicateInfos[detail::get_id(order)].kind ==
        PredicateKind::partialOrder) {
      PredicateInfo &resultInfo = m_predicateInfos[detail::get_id(result)];
      resultInfo.declaredKind = PredicateKind::intervalIntersects;
      resultInfo.kind = PredicateKind::intervalIntersects;
      resultInfo.declaredPrimarySource = detail::get_id(order);
      resultInfo.declaredSecondarySource = detail::get_id(elements);
      resultInfo.primarySource = detail::get_id(order);
      resultInfo.secondarySource = detail::get_id(elements);
      const bool stratified = recompute_strata();
      assert(stratified);
      (void)stratified;
      return result;
    }

    const Term before{make_variable()};
    const Term middle{make_variable()};
    const Term after{make_variable()};
    const std::array<Term, 2> beforeAfter{before, after};
    const std::array<Term, 2> beforeMiddle{before, middle};
    const std::array<Term, 2> middleAfter{middle, after};
    const std::array<Term, 1> selected{middle};
    const std::array body{
        Atom{.predicate = order, .arguments = beforeMiddle},
        Atom{.predicate = order, .arguments = middleAfter},
        Atom{.predicate = elements, .arguments = selected},
    };
    rule(Rule{
        .head = Atom{.predicate = result, .arguments = beforeAfter},
        .body = body,
    });
    return result;
  }

  [[nodiscard]] Variable variable() noexcept {
    assert(!m_evaluating);
    return make_variable();
  }

  void rule(Rule rule) {
    assert(!m_evaluating);
    assert(isValid(rule));

    AtomArguments headArguments = copy_arguments(rule.head.arguments);
    Vector<AtomInfo, allocator> body{m_alloc};
    body.reserve(rule.body.size());
    for (const Atom &atom : rule.body) {
      body.push_back(AtomInfo{
          .predicate = atom.predicate,
          .arguments = copy_arguments(atom.arguments),
      });
    }
    Vector<AtomInfo, allocator> negativeBody{m_alloc};
    negativeBody.reserve(rule.negativeBody.size());
    for (const Atom &atom : rule.negativeBody) {
      negativeBody.push_back(AtomInfo{
          .predicate = atom.predicate,
          .arguments = copy_arguments(atom.arguments),
      });
    }

    RuleInfo storedRule{
        .head =
            AtomInfo{
                .predicate = rule.head.predicate,
                .arguments = std::move(headArguments),
            },
        .body = std::move(body),
        .negativeBody = std::move(negativeBody),
    };
    classify_transitive_closure(storedRule);
    m_predicateInfos[detail::get_id(rule.head.predicate)]
        .relatedRules.push_back(m_rules.size());
    m_rules.push_back(std::move(storedRule));
    ++m_programVersion;
    refresh_physical_plans();
    const bool stratified = recompute_strata();
    assert(stratified);
    (void)stratified;
    invalidate_materializations();
  }

  void insert(Fact fact) {
    assert(!m_evaluating);
    assert(isValid(fact));

    PredicateInfo &predicateInfo =
        m_predicateInfos[detail::get_id(fact.predicate)];
    if (!insert_tuple(predicateInfo.assertions, fact.arguments)) {
      return;
    }
    ++m_programVersion;
    refresh_physical_plans();
    const bool stratified = recompute_strata();
    assert(stratified);
    (void)stratified;
    invalidate_materializations();
  }

  [[nodiscard]] std::generator<Substitution> query(Atom atom) {
    assert(!m_evaluating);
    assert(isValid(atom));
    ensure_physical_plans();
    return query_impl(atom.predicate, copy_arguments(atom.arguments));
  }

  [[nodiscard]] bool contains(Fact fact) {
    assert(isValid(fact));

    AtomArguments arguments;
    for (const Constant constant : fact.arguments) {
      arguments.emplace_back(constant);
    }
    for ([[maybe_unused]] const Substitution substitution : query(Atom{
             .predicate = fact.predicate,
             .arguments = arguments,
         })) {
      return true;
    }
    return false;
  }

  void setTableCacheLimit(std::size_t limit) {
    assert(!m_evaluating);
    m_tableCacheLimit = limit;
    enforce_table_cache_limit();
  }

  [[nodiscard]] std::size_t tableCacheLimit() const noexcept {
    return m_tableCacheLimit;
  }

  [[nodiscard]] std::size_t tableCacheUsage() const noexcept {
    return m_tableCacheUsage;
  }

  [[nodiscard]] std::size_t tableCacheSize() const noexcept {
    std::size_t size = 0;
    for (const PredicateInfo &predicate : m_predicateInfos) {
      size += predicate.materializedValid ? 1 : 0;
    }
    return size;
  }

private:
  static constexpr std::size_t noDelta = std::size_t(-1);
  static constexpr uint32_t noTuple = std::numeric_limits<uint32_t>::max();

  using TupleIndices = Vector<uint32_t, allocator>;
  using TupleIndex = HashMap<uint64_t, uint32_t, std::hash<uint64_t>,
                             std::equal_to<uint64_t>, allocator>;
  using ArgumentIndex = HashMap<uint64_t, TupleIndices, std::hash<uint64_t>,
                                std::equal_to<uint64_t>, allocator>;

  struct Relation {
    explicit Relation(const allocator &alloc, bool indexArguments,
                      uint32_t arity)
        : arguments(alloc), tupleIndex(alloc), tupleCollisionNext(alloc),
          argumentIndex(alloc), arity(arity), tupleIndexed(indexArguments),
          indexArguments(indexArguments) {}

    [[nodiscard]] std::size_t size() const noexcept { return tupleCount; }
    [[nodiscard]] bool empty() const noexcept { return tupleCount == 0; }
    [[nodiscard]] span<const Constant> tuple(std::size_t index) const noexcept {
      const Constant *data = arguments.data();
      if (arity != 0) {
        data += index * arity;
      }
      return span<const Constant>{data, arity};
    }

    Vector<Constant, allocator> arguments;
    TupleIndex tupleIndex;
    Vector<uint32_t, allocator> tupleCollisionNext;
    ArgumentIndex argumentIndex;
    uint32_t arity;
    uint32_t tupleCount = 0;
    bool tupleIndexed;
    bool indexArguments;
  };

  struct RelationSelection {
    bool indexed;
    const TupleIndices *indices;
    uint32_t exactTuple = noTuple;
  };

  enum class PredicateKind : uint8_t {
    ordinary,
    partialOrder,
    cover,
    uniqueCover,
    between,
    intervalIntersects,
  };

  struct PredicateInfo {
    uint32_t arity;
    uint32_t stratum;
    bool dependsOnNegation;
    Relation assertions;
    Relation materialized;
    bool materializedValid;
    uint64_t lastAccess;
    Vector<uint64_t, allocator> relatedRules;
    PredicateKind declaredKind = PredicateKind::ordinary;
    PredicateKind kind = PredicateKind::ordinary;
    uint64_t declaredPrimarySource = std::numeric_limits<uint64_t>::max();
    uint64_t declaredSecondarySource = std::numeric_limits<uint64_t>::max();
    uint64_t primarySource = std::numeric_limits<uint64_t>::max();
    uint64_t secondarySource = std::numeric_limits<uint64_t>::max();
    uint32_t secondaryArgument = 0;
    bool inferredPlan = false;
    uint64_t rejectedPlanVersion = std::numeric_limits<uint64_t>::max();
    std::size_t specializedUsage = 0;
    BitVector<uint64_t, allocator> virtualSelection;
    bool virtualSelectionValid = false;
  };

  struct PartialOrderClosure {
    explicit PartialOrderClosure(const allocator &alloc)
        : nodeLookup(alloc), nodes(alloc), generators(alloc), reachable(alloc),
          predecessors(alloc), deltaReachable(alloc), deltaPredecessors(alloc),
          pendingGenerators(alloc) {}

    Vector<uint32_t, allocator> nodeLookup;
    Vector<Constant, allocator> nodes;
    Vector<BitVector<uint64_t, allocator>, allocator> generators;
    Vector<BitVector<uint64_t, allocator>, allocator> reachable;
    Vector<BitVector<uint64_t, allocator>, allocator> predecessors;
    Vector<BitVector<uint64_t, allocator>, allocator> deltaReachable;
    Vector<BitVector<uint64_t, allocator>, allocator> deltaPredecessors;
    Vector<BitVector<uint64_t, allocator>, allocator> pendingGenerators;
    std::size_t reachablePairCount = 0;
    std::size_t deltaPairCount = 0;
    std::size_t pendingPairCount = 0;
  };

  struct AtomInfo {
    Predicate predicate;
    AtomArguments arguments;
  };

  struct RuleInfo {
    AtomInfo head;
    Vector<AtomInfo, allocator> body;
    Vector<AtomInfo, allocator> negativeBody;
    std::size_t transitiveSeedBody = noDelta;
    std::size_t transitiveDeltaBody = noDelta;
    bool dagTransitiveClosure = false;
    uint64_t dagGenerator = std::numeric_limits<uint64_t>::max();
  };

  struct SourceOverride {
    std::size_t bodyIndex = noDelta;
    const Relation *relation = nullptr;
  };

  struct Binding {
    explicit Binding(const allocator &alloc) : bindings(alloc) {}

    SmallVector<std::pair<Variable, Constant>, detail::MAX_BODY, allocator>
        bindings;
  };

  struct PartialOrderFilterGroup {
    PartialOrderFilterGroup(std::size_t nodeCount, const allocator &alloc)
        : left(nodeCount, alloc), right(nodeCount, alloc) {}

    InplaceVector<Constant, detail::MAX_ARITY> sharedValues;
    BitVector<uint64_t, allocator> left;
    BitVector<uint64_t, allocator> right;
  };

  class EvaluationGuard {
  public:
    explicit EvaluationGuard(Engine &engine) noexcept
        : m_engine(engine), m_variableCount(engine.m_nextVariable) {
      assert(!m_engine.m_evaluating);
      m_engine.m_evaluating = true;
    }

    EvaluationGuard(const EvaluationGuard &) = delete;
    EvaluationGuard &operator=(const EvaluationGuard &) = delete;

    ~EvaluationGuard() {
      m_engine.m_nextVariable = m_variableCount;
      m_engine.clear_virtual_selections();
      m_engine.m_evaluating = false;
      m_engine.enforce_table_cache_limit();
    }

  private:
    Engine &m_engine;
    uint64_t m_variableCount;
  };

private: // Query projection
  [[nodiscard]] static AtomArguments
  copy_arguments(span<const Term> arguments) {
    assert(arguments.size() <= detail::MAX_ARITY);
    AtomArguments copy;
    for (const Term argument : arguments) {
      copy.push_back(argument);
    }
    return copy;
  }

  std::generator<Substitution> query_impl(Predicate predicate,
                                          AtomArguments arguments) {
    EvaluationGuard guard{*this};

    assert(arguments.size() <= detail::MAX_ARITY);
    InplaceVector<Variable, detail::MAX_ARITY> queryVariables;
    for (const Term term : arguments) {
      if (!term.isVariable()) {
        continue;
      }
      const Variable variable = term.variable();
      if (std::ranges::find(queryVariables, variable) == queryVariables.end()) {
        queryVariables.push_back(variable);
      }
    }

    materialize(predicate);
    PredicateInfo &predicateInfo = m_predicateInfos[detail::get_id(predicate)];
    predicateInfo.lastAccess = ++m_cacheClock;

    Binding selectionBinding{m_alloc};
    const AtomInfo queryAtom{
        .predicate = predicate,
        .arguments = arguments,
    };

    const auto project =
        [&](span<const Constant> answer) -> std::generator<Substitution> {
      Binding binding{m_alloc};
      if (!unify_tuple(arguments, answer, binding)) {
        co_return;
      }

      InplaceVector<Constant, detail::MAX_ARITY> values;
      for (const Variable variable : queryVariables) {
        const Term value = resolve(Term{variable}, binding);
        if (value.isVariable()) {
          co_return;
        }
        values.push_back(value.constant());
      }
      co_yield Substitution{
          .variables = queryVariables,
          .arguments = values,
      };
    };

    if (predicateInfo.kind == PredicateKind::partialOrder) {
      for (const std::array<Constant, 2> answer : partial_order_query_answers(
               static_cast<uint32_t>(detail::get_id(predicate)), arguments)) {
        for (const Substitution substitution : project(answer)) {
          co_yield substitution;
        }
      }
      co_return;
    }

    const Relation &queryRelation = evaluation_relation(predicateInfo);
    const RelationSelection selection =
        select_tuples(queryRelation, queryAtom, selectionBinding);

    if (!selection.indexed) {
      for (uint32_t index = 0; index < queryRelation.size(); ++index) {
        for (const Substitution substitution :
             project(queryRelation.tuple(index))) {
          co_yield substitution;
        }
      }
    } else if (selection.indices != nullptr) {
      for (const uint32_t index : *selection.indices) {
        for (const Substitution substitution :
             project(queryRelation.tuple(index))) {
          co_yield substitution;
        }
      }
    } else if (selection.exactTuple != noTuple) {
      for (uint32_t index = selection.exactTuple; index != noTuple;
           index = queryRelation.tupleCollisionNext[index]) {
        for (const Substitution substitution :
             project(queryRelation.tuple(index))) {
          co_yield substitution;
        }
      }
    }
  }

private: // Set-at-a-time materialization
  void classify_transitive_closure(RuleInfo &rule) const noexcept {
    if (!rule.negativeBody.empty() || rule.head.arguments.size() != 2 ||
        rule.body.size() != 2 || rule.body[0].arguments.size() != 2 ||
        rule.body[1].arguments.size() != 2) {
      return;
    }

    const Term headFirst = rule.head.arguments[0];
    const Term headSecond = rule.head.arguments[1];
    if (!headFirst.isVariable() || !headSecond.isVariable() ||
        headFirst.variable() == headSecond.variable()) {
      return;
    }

    const auto matches = [&](std::size_t firstIndex,
                             std::size_t secondIndex) noexcept {
      const AtomInfo &firstAtom = rule.body[firstIndex];
      const AtomInfo &secondAtom = rule.body[secondIndex];
      if (!firstAtom.arguments[0].isVariable() ||
          !firstAtom.arguments[1].isVariable() ||
          !secondAtom.arguments[0].isVariable() ||
          !secondAtom.arguments[1].isVariable()) {
        return false;
      }
      const Variable first = headFirst.variable();
      const Variable middle = firstAtom.arguments[1].variable();
      const Variable second = headSecond.variable();
      return firstAtom.arguments[0].variable() == first && middle != first &&
             middle != second && secondAtom.arguments[0].variable() == middle &&
             secondAtom.arguments[1].variable() == second;
    };

    std::size_t firstIndex = 0;
    std::size_t secondIndex = 1;
    if (!matches(firstIndex, secondIndex)) {
      std::swap(firstIndex, secondIndex);
      if (!matches(firstIndex, secondIndex)) {
        return;
      }
    }

    const bool firstRecursive =
        rule.body[firstIndex].predicate == rule.head.predicate;
    const bool secondRecursive =
        rule.body[secondIndex].predicate == rule.head.predicate;
    if (firstRecursive && secondRecursive) {
      rule.transitiveSeedBody = firstIndex;
      rule.transitiveDeltaBody = secondIndex;
      rule.dagTransitiveClosure = true;
    } else if (firstRecursive != secondRecursive) {
      rule.dagTransitiveClosure = true;
      rule.dagGenerator = detail::get_id(
          rule.body[firstRecursive ? secondIndex : firstIndex].predicate);
    }
  }

  [[nodiscard]] static bool
  is_transitive_closure(const RuleInfo &rule) noexcept {
    return rule.transitiveSeedBody != noDelta;
  }

  [[nodiscard]] static bool
  is_dag_transitive_closure(const RuleInfo &rule) noexcept {
    return rule.dagTransitiveClosure;
  }

  [[nodiscard]] static bool same_variable(Term term,
                                          Variable variable) noexcept {
    return term.isVariable() && term.variable() == variable;
  }

  [[nodiscard]] static bool atom_has_arguments(const AtomInfo &atom,
                                               Variable first,
                                               Variable second) noexcept {
    return atom.arguments.size() == 2 &&
           same_variable(atom.arguments[0], first) &&
           same_variable(atom.arguments[1], second);
  }

  [[nodiscard]] bool rule_references_predicate(const RuleInfo &rule,
                                               uint64_t predicateId) const {
    const auto references = [&](const AtomInfo &atom) noexcept {
      return detail::get_id(atom.predicate) == predicateId;
    };
    return std::ranges::any_of(rule.body, references) ||
           std::ranges::any_of(rule.negativeBody, references);
  }

  [[nodiscard]] bool is_exact_transitive_closure(uint32_t id) const {
    const PredicateInfo &predicate = m_predicateInfos[id];
    if (predicate.declaredKind != PredicateKind::ordinary ||
        predicate.arity != 2 ||
        predicate.rejectedPlanVersion == m_programVersion) {
      return false;
    }

    const RuleInfo *closureRule = nullptr;
    for (const uint64_t ruleId : predicate.relatedRules) {
      const RuleInfo &rule = m_rules[ruleId];
      if (is_dag_transitive_closure(rule)) {
        if (closureRule != nullptr) {
          return false;
        }
        closureRule = &rule;
      } else if (rule_references_predicate(rule, id)) {
        return false;
      }
    }
    if (closureRule == nullptr) {
      return false;
    }
    if (is_transitive_closure(*closureRule)) {
      return true;
    }
    if (!predicate.assertions.empty() || predicate.relatedRules.size() != 2) {
      return false;
    }

    for (const uint64_t ruleId : predicate.relatedRules) {
      const RuleInfo &seed = m_rules[ruleId];
      if (&seed == closureRule) {
        continue;
      }
      if (!seed.negativeBody.empty() || seed.head.arguments.size() != 2 ||
          seed.body.size() != 1 || !seed.head.arguments[0].isVariable() ||
          !seed.head.arguments[1].isVariable()) {
        return false;
      }
      const Variable first = seed.head.arguments[0].variable();
      const Variable second = seed.head.arguments[1].variable();
      return first != second &&
             detail::get_id(seed.body[0].predicate) ==
                 closureRule->dagGenerator &&
             atom_has_arguments(seed.body[0], first, second);
    }
    return false;
  }

  [[nodiscard]] bool match_path_rule(const RuleInfo &rule,
                                     uint32_t &sourceId) const noexcept {
    if (!rule.negativeBody.empty() || rule.head.arguments.size() != 2 ||
        rule.body.size() != 2 || !rule.head.arguments[0].isVariable() ||
        !rule.head.arguments[1].isVariable()) {
      return false;
    }
    const Variable before = rule.head.arguments[0].variable();
    const Variable after = rule.head.arguments[1].variable();
    if (before == after || rule.body[0].predicate != rule.body[1].predicate ||
        rule.body[0].arguments.size() != 2 ||
        rule.body[1].arguments.size() != 2) {
      return false;
    }
    sourceId = static_cast<uint32_t>(detail::get_id(rule.body[0].predicate));
    const auto matches = [&](const AtomInfo &first,
                             const AtomInfo &second) noexcept {
      if (!same_variable(first.arguments[0], before) ||
          !first.arguments[1].isVariable()) {
        return false;
      }
      const Variable middle = first.arguments[1].variable();
      return middle != before && middle != after &&
             same_variable(second.arguments[0], middle) &&
             same_variable(second.arguments[1], after);
    };
    return matches(rule.body[0], rule.body[1]) ||
           matches(rule.body[1], rule.body[0]);
  }

  [[nodiscard]] bool match_cover(uint32_t id, uint32_t &sourceId) const {
    const PredicateInfo &predicate = m_predicateInfos[id];
    if (predicate.declaredKind != PredicateKind::ordinary ||
        predicate.arity != 2 || !predicate.assertions.empty() ||
        predicate.relatedRules.size() != 1) {
      return false;
    }
    const RuleInfo &rule = m_rules[predicate.relatedRules[0]];
    if (rule.head.arguments.size() != 2 || rule.body.size() != 1 ||
        rule.negativeBody.size() != 1 || !rule.head.arguments[0].isVariable() ||
        !rule.head.arguments[1].isVariable()) {
      return false;
    }
    const Variable before = rule.head.arguments[0].variable();
    const Variable after = rule.head.arguments[1].variable();
    const AtomInfo &ordered = rule.body[0];
    const AtomInfo &negative = rule.negativeBody[0];
    if (!atom_has_arguments(ordered, before, after) ||
        !atom_has_arguments(negative, before, after)) {
      return false;
    }
    sourceId = static_cast<uint32_t>(detail::get_id(ordered.predicate));
    const uint32_t helperId =
        static_cast<uint32_t>(detail::get_id(negative.predicate));
    if (sourceId >= m_predicateInfos.size() ||
        m_predicateInfos[sourceId].kind != PredicateKind::partialOrder ||
        helperId >= m_predicateInfos.size()) {
      return false;
    }
    const PredicateInfo &helper = m_predicateInfos[helperId];
    if (!helper.assertions.empty() || helper.relatedRules.size() != 1) {
      return false;
    }
    uint32_t helperSource = 0;
    return match_path_rule(m_rules[helper.relatedRules[0]], helperSource) &&
           helperSource == sourceId;
  }

  [[nodiscard]] bool
  match_interval_intersects(uint32_t id, uint32_t &orderId,
                            uint32_t &elementsId,
                            uint32_t &elementsArgument) const {
    const PredicateInfo &predicate = m_predicateInfos[id];
    if (predicate.declaredKind != PredicateKind::ordinary ||
        predicate.arity != 2 || !predicate.assertions.empty() ||
        predicate.relatedRules.size() != 1) {
      return false;
    }
    const RuleInfo &rule = m_rules[predicate.relatedRules[0]];
    if (!rule.negativeBody.empty() || rule.head.arguments.size() != 2 ||
        rule.body.size() != 3 || !rule.head.arguments[0].isVariable() ||
        !rule.head.arguments[1].isVariable() ||
        rule.head.arguments[0].variable() ==
            rule.head.arguments[1].variable()) {
      return false;
    }
    const Variable before = rule.head.arguments[0].variable();
    const Variable after = rule.head.arguments[1].variable();
    for (std::size_t firstIndex = 0; firstIndex < rule.body.size();
         ++firstIndex) {
      for (std::size_t secondIndex = 0; secondIndex < rule.body.size();
           ++secondIndex) {
        if (firstIndex == secondIndex) {
          continue;
        }
        const AtomInfo &first = rule.body[firstIndex];
        const AtomInfo &second = rule.body[secondIndex];
        if (first.predicate != second.predicate ||
            first.arguments.size() != 2 || second.arguments.size() != 2 ||
            !same_variable(first.arguments[0], before) ||
            !first.arguments[1].isVariable()) {
          continue;
        }
        const Variable middle = first.arguments[1].variable();
        if (middle == before || middle == after ||
            !same_variable(second.arguments[0], middle) ||
            !same_variable(second.arguments[1], after)) {
          continue;
        }
        const std::size_t unaryIndex = 3 - firstIndex - secondIndex;
        const AtomInfo &elements = rule.body[unaryIndex];
        std::size_t middleOccurrences = 0;
        std::size_t middleIndex = 0;
        for (std::size_t argumentIndex = 0;
             argumentIndex < elements.arguments.size(); ++argumentIndex) {
          if (same_variable(elements.arguments[argumentIndex], middle)) {
            ++middleOccurrences;
            middleIndex = argumentIndex;
          }
        }
        if (middleOccurrences != 1) {
          continue;
        }
        orderId = static_cast<uint32_t>(detail::get_id(first.predicate));
        elementsId = static_cast<uint32_t>(detail::get_id(elements.predicate));
        elementsArgument = static_cast<uint32_t>(middleIndex);
        return orderId < m_predicateInfos.size() &&
               elementsId < m_predicateInfos.size() &&
               m_predicateInfos[orderId].kind == PredicateKind::partialOrder &&
               m_predicateInfos[elementsId].arity == elements.arguments.size();
      }
    }
    return false;
  }

  [[nodiscard]] bool match_comparability(uint32_t id,
                                         uint32_t &sourceId) const {
    const PredicateInfo &predicate = m_predicateInfos[id];
    if (predicate.arity != 2 || !predicate.assertions.empty() ||
        predicate.relatedRules.size() != 2) {
      return false;
    }
    bool foundForward = false;
    bool foundReverse = false;
    uint32_t matchedSource = std::numeric_limits<uint32_t>::max();
    for (const uint64_t ruleId : predicate.relatedRules) {
      const RuleInfo &rule = m_rules[ruleId];
      if (!rule.negativeBody.empty() || rule.head.arguments.size() != 2 ||
          rule.body.size() != 1 || !rule.head.arguments[0].isVariable() ||
          !rule.head.arguments[1].isVariable()) {
        return false;
      }
      const Variable first = rule.head.arguments[0].variable();
      const Variable second = rule.head.arguments[1].variable();
      const AtomInfo &source = rule.body[0];
      if (source.arguments.size() != 2) {
        return false;
      }
      const uint32_t currentSource =
          static_cast<uint32_t>(detail::get_id(source.predicate));
      if (matchedSource == std::numeric_limits<uint32_t>::max()) {
        matchedSource = currentSource;
      } else if (matchedSource != currentSource) {
        return false;
      }
      if (atom_has_arguments(source, first, second)) {
        foundForward = true;
      } else if (atom_has_arguments(source, second, first)) {
        foundReverse = true;
      } else {
        return false;
      }
    }
    sourceId = matchedSource;
    return foundForward && foundReverse && sourceId < m_predicateInfos.size() &&
           m_predicateInfos[sourceId].kind == PredicateKind::partialOrder;
  }

  [[nodiscard]] bool match_unique_helper(uint32_t helperId,
                                         uint32_t immediateId,
                                         uint32_t &comparabilityId,
                                         bool &successor) const {
    const PredicateInfo &helper = m_predicateInfos[helperId];
    if (helper.arity != 2 || !helper.assertions.empty() ||
        helper.relatedRules.size() != 1) {
      return false;
    }
    const RuleInfo &rule = m_rules[helper.relatedRules[0]];
    if (!rule.negativeBody.empty() || rule.head.arguments.size() != 2 ||
        rule.body.size() != 2 || !rule.head.arguments[0].isVariable() ||
        !rule.head.arguments[1].isVariable()) {
      return false;
    }
    const Variable before = rule.head.arguments[0].variable();
    const Variable after = rule.head.arguments[1].variable();
    for (std::size_t immediateIndex = 0; immediateIndex < 2; ++immediateIndex) {
      const AtomInfo &immediate = rule.body[immediateIndex];
      const AtomInfo &comparable = rule.body[1 - immediateIndex];
      if (detail::get_id(immediate.predicate) != immediateId ||
          immediate.arguments.size() != 2 || comparable.arguments.size() != 2) {
        continue;
      }
      const uint32_t currentComparability =
          static_cast<uint32_t>(detail::get_id(comparable.predicate));
      if (same_variable(immediate.arguments[0], before) &&
          immediate.arguments[1].isVariable()) {
        const Variable other = immediate.arguments[1].variable();
        if (other != before && other != after &&
            atom_has_arguments(comparable, after, other)) {
          comparabilityId = currentComparability;
          successor = true;
          return true;
        }
      }
      if (same_variable(immediate.arguments[1], after) &&
          immediate.arguments[0].isVariable()) {
        const Variable other = immediate.arguments[0].variable();
        if (other != before && other != after &&
            atom_has_arguments(comparable, before, other)) {
          comparabilityId = currentComparability;
          successor = false;
          return true;
        }
      }
    }
    return false;
  }

  [[nodiscard]] bool match_unique_cover(uint32_t id, uint32_t &orderId,
                                        uint32_t &comparabilityOrderId) const {
    const PredicateInfo &predicate = m_predicateInfos[id];
    if (predicate.declaredKind != PredicateKind::ordinary ||
        predicate.arity != 2 || !predicate.assertions.empty() ||
        predicate.relatedRules.size() != 1) {
      return false;
    }
    const RuleInfo &rule = m_rules[predicate.relatedRules[0]];
    if (rule.head.arguments.size() != 2 || rule.body.size() != 1 ||
        rule.negativeBody.size() != 2 || !rule.head.arguments[0].isVariable() ||
        !rule.head.arguments[1].isVariable()) {
      return false;
    }
    const Variable before = rule.head.arguments[0].variable();
    const Variable after = rule.head.arguments[1].variable();
    const AtomInfo &immediate = rule.body[0];
    const uint32_t immediateId =
        static_cast<uint32_t>(detail::get_id(immediate.predicate));
    if (!atom_has_arguments(immediate, before, after) ||
        immediateId >= m_predicateInfos.size() ||
        m_predicateInfos[immediateId].kind != PredicateKind::cover) {
      return false;
    }

    bool foundSuccessor = false;
    bool foundPredecessor = false;
    uint32_t comparabilityId = std::numeric_limits<uint32_t>::max();
    for (const AtomInfo &negative : rule.negativeBody) {
      if (!atom_has_arguments(negative, before, after)) {
        return false;
      }
      const uint32_t helperId =
          static_cast<uint32_t>(detail::get_id(negative.predicate));
      uint32_t currentComparability = 0;
      bool successor = false;
      if (helperId >= m_predicateInfos.size() ||
          !match_unique_helper(helperId, immediateId, currentComparability,
                               successor)) {
        return false;
      }
      if (comparabilityId == std::numeric_limits<uint32_t>::max()) {
        comparabilityId = currentComparability;
      } else if (comparabilityId != currentComparability) {
        return false;
      }
      foundSuccessor |= successor;
      foundPredecessor |= !successor;
    }
    uint32_t matchedComparabilityOrder = 0;
    if (!foundSuccessor || !foundPredecessor ||
        comparabilityId >= m_predicateInfos.size() ||
        !match_comparability(comparabilityId, matchedComparabilityOrder)) {
      return false;
    }
    orderId =
        static_cast<uint32_t>(m_predicateInfos[immediateId].primarySource);
    comparabilityOrderId = matchedComparabilityOrder;
    return true;
  }

  void refresh_physical_plans() {
    for (PredicateInfo &predicate : m_predicateInfos) {
      predicate.kind = predicate.declaredKind;
      predicate.primarySource = predicate.declaredPrimarySource;
      predicate.secondarySource = predicate.declaredSecondarySource;
      predicate.secondaryArgument = 0;
      predicate.inferredPlan = false;
    }

    for (uint32_t id = 0; id < m_predicateInfos.size(); ++id) {
      if (is_exact_transitive_closure(id)) {
        m_predicateInfos[id].kind = PredicateKind::partialOrder;
        m_predicateInfos[id].inferredPlan = true;
      }
    }

    for (uint32_t id = 0; id < m_predicateInfos.size(); ++id) {
      PredicateInfo &predicate = m_predicateInfos[id];
      if (predicate.declaredKind != PredicateKind::ordinary) {
        continue;
      }
      uint32_t primarySource = 0;
      uint32_t secondarySource = 0;
      uint32_t secondaryArgument = 0;
      if (match_cover(id, primarySource)) {
        predicate.kind = PredicateKind::cover;
        predicate.primarySource = primarySource;
        predicate.inferredPlan = true;
      } else if (match_interval_intersects(id, primarySource, secondarySource,
                                           secondaryArgument)) {
        predicate.kind = PredicateKind::intervalIntersects;
        predicate.primarySource = primarySource;
        predicate.secondarySource = secondarySource;
        predicate.secondaryArgument = secondaryArgument;
        predicate.inferredPlan = true;
      }
    }

    for (uint32_t id = 0; id < m_predicateInfos.size(); ++id) {
      PredicateInfo &predicate = m_predicateInfos[id];
      if (predicate.declaredKind != PredicateKind::ordinary) {
        continue;
      }
      uint32_t orderId = 0;
      uint32_t comparabilityOrderId = 0;
      if (match_unique_cover(id, orderId, comparabilityOrderId)) {
        predicate.kind = PredicateKind::uniqueCover;
        predicate.primarySource = orderId;
        predicate.secondarySource = comparabilityOrderId;
        predicate.inferredPlan = true;
      }
    }
    m_optimizedVersion = m_programVersion;
  }

  void ensure_physical_plans() {
    if (m_optimizedVersion == m_programVersion) {
      return;
    }
    refresh_physical_plans();
    const bool stratified = recompute_strata();
    assert(stratified);
    (void)stratified;
    invalidate_materializations();
  }

  [[nodiscard]] static bool
  relation_ready(const PredicateInfo &predicate) noexcept {
    const bool derivedSpecialization =
        predicate.kind == PredicateKind::cover ||
        predicate.kind == PredicateKind::uniqueCover ||
        predicate.kind == PredicateKind::intervalIntersects;
    return (!derivedSpecialization && predicate.relatedRules.empty()) ||
           predicate.materializedValid;
  }

  [[nodiscard]] static bool
  physical_plan_replaces_rules(const PredicateInfo &predicate) noexcept {
    return predicate.inferredPlan &&
           (predicate.kind == PredicateKind::cover ||
            predicate.kind == PredicateKind::uniqueCover ||
            predicate.kind == PredicateKind::intervalIntersects);
  }

  [[nodiscard]] static const Relation &
  evaluation_relation(const PredicateInfo &predicate) noexcept {
    const bool derivedSpecialization =
        predicate.kind == PredicateKind::cover ||
        predicate.kind == PredicateKind::uniqueCover ||
        predicate.kind == PredicateKind::intervalIntersects;
    return predicate.relatedRules.empty() && !derivedSpecialization
               ? predicate.assertions
               : predicate.materialized;
  }

  [[nodiscard]] uint32_t partial_order_node(PartialOrderClosure &closure,
                                            Constant constant) {
    const uint64_t key = detail::get_id(constant);
    if (key < closure.nodeLookup.size() && closure.nodeLookup[key] != 0) {
      return closure.nodeLookup[key] - 1;
    }
    if (key >= closure.nodeLookup.size()) {
      closure.nodeLookup.resize(key + 1, uint32_t{0});
    }
    const uint32_t node = static_cast<uint32_t>(closure.nodes.size());
    closure.nodes.push_back(constant);
    closure.nodeLookup[key] = node + 1;
    const std::size_t nodeCount = closure.nodes.size();
    for (BitVector<uint64_t, allocator> &row : closure.generators) {
      row.resize(nodeCount);
    }
    for (BitVector<uint64_t, allocator> &row : closure.reachable) {
      row.resize(nodeCount);
    }
    for (BitVector<uint64_t, allocator> &row : closure.predecessors) {
      row.resize(nodeCount);
    }
    for (BitVector<uint64_t, allocator> &row : closure.deltaReachable) {
      row.resize(nodeCount);
    }
    for (BitVector<uint64_t, allocator> &row : closure.deltaPredecessors) {
      row.resize(nodeCount);
    }
    for (BitVector<uint64_t, allocator> &row : closure.pendingGenerators) {
      row.resize(nodeCount);
    }
    closure.generators.emplace_back(nodeCount, m_alloc);
    closure.reachable.emplace_back(nodeCount, m_alloc);
    closure.predecessors.emplace_back(nodeCount, m_alloc);
    closure.deltaReachable.emplace_back(nodeCount, m_alloc);
    closure.deltaPredecessors.emplace_back(nodeCount, m_alloc);
    closure.pendingGenerators.emplace_back(nodeCount, m_alloc);
    return node;
  }

  [[nodiscard]] static uint32_t
  partial_order_node_index(const PartialOrderClosure &closure,
                           Constant constant) noexcept {
    const uint64_t id = detail::get_id(constant);
    return id < closure.nodeLookup.size() && closure.nodeLookup[id] != 0
               ? closure.nodeLookup[id] - 1
               : noTuple;
  }

  void queue_partial_order_edge(uint32_t predicateId, Constant before,
                                Constant after) {
    PartialOrderClosure &closure = m_partialOrderClosures[predicateId];
    const uint32_t beforeIndex = partial_order_node(closure, before);
    const uint32_t afterIndex = partial_order_node(closure, after);
    if (closure.reachable[beforeIndex].test(afterIndex) ||
        closure.pendingGenerators[beforeIndex].test(afterIndex)) {
      return;
    }
    closure.pendingGenerators[beforeIndex].set(afterIndex);
    ++closure.pendingPairCount;
  }

  [[nodiscard]] bool expand_partial_order(PartialOrderClosure &closure,
                                          const Relation &edges,
                                          bool allowFallback) {
    (void)allowFallback;
    for (std::size_t index = 0; index < edges.size(); ++index) {
      const span<const Constant> edge = edges.tuple(index);
      const uint32_t before = partial_order_node(closure, edge[0]);
      const uint32_t after = partial_order_node(closure, edge[1]);
      if (!closure.reachable[before].test(after) &&
          !closure.pendingGenerators[before].test(after)) {
        closure.pendingGenerators[before].set(after);
        ++closure.pendingPairCount;
      }
    }
    if (closure.pendingPairCount == 0) {
      closure.deltaPairCount = 0;
      for (BitVector<uint64_t, allocator> &row : closure.deltaReachable) {
        row.reset_all();
      }
      for (BitVector<uint64_t, allocator> &row : closure.deltaPredecessors) {
        row.reset_all();
      }
      return true;
    }

    Vector<BitVector<uint64_t, allocator>, allocator> previous{
        closure.reachable};
    for (std::size_t node = 0; node < closure.nodes.size(); ++node) {
      closure.generators[node] |= closure.pendingGenerators[node];
      closure.pendingGenerators[node].reset_all();
    }
    closure.pendingPairCount = 0;
    const std::size_t nodeCount = closure.nodes.size();
    Vector<uint32_t, allocator> indegree(nodeCount, uint32_t{0}, m_alloc);
    for (const BitVector<uint64_t, allocator> &successors :
         closure.generators) {
      successors.for_each_set_bit(
          [&](std::size_t successor) { ++indegree[successor]; });
    }

    Vector<uint32_t, allocator> topological{m_alloc};
    topological.reserve(nodeCount);
    for (uint32_t node = 0; node < nodeCount; ++node) {
      if (indegree[node] == 0) {
        topological.push_back(node);
      }
    }
    for (std::size_t index = 0; index < topological.size(); ++index) {
      const uint32_t node = topological[index];
      closure.generators[node].for_each_set_bit([&](std::size_t successor) {
        if (--indegree[successor] == 0) {
          topological.push_back(static_cast<uint32_t>(successor));
        }
      });
    }
    if (topological.size() != nodeCount) {
      assert(allowFallback);
      return false;
    }

    Vector<BitVector<uint64_t, allocator>, allocator> reachable{m_alloc};
    reachable.reserve(nodeCount);
    for (std::size_t node = 0; node < nodeCount; ++node) {
      reachable.emplace_back(nodeCount, m_alloc);
    }
    for (std::size_t index = topological.size(); index > 0; --index) {
      const uint32_t node = topological[index - 1];
      closure.generators[node].for_each_set_bit([&](std::size_t successor) {
        reachable[node].set(successor);
        reachable[node] |= reachable[successor];
      });
    }

    Vector<uint32_t, allocator> topologicalRank(nodeCount, uint32_t{0},
                                                m_alloc);
    for (uint32_t rank = 0; rank < topological.size(); ++rank) {
      topologicalRank[topological[rank]] = rank;
    }
    Vector<BitVector<uint64_t, allocator>, allocator> compactGenerators{
        m_alloc};
    compactGenerators.reserve(nodeCount);
    for (std::size_t node = 0; node < nodeCount; ++node) {
      compactGenerators.emplace_back(nodeCount, m_alloc);
    }
    BitVector<uint64_t, allocator> covered(nodeCount, m_alloc);
    for (uint32_t before = 0; before < nodeCount; ++before) {
      covered.reset_all();
      for (uint32_t rank = topologicalRank[before] + 1; rank < nodeCount;
           ++rank) {
        const uint32_t after = topological[rank];
        if (!reachable[before].test(after) || covered.test(after)) {
          continue;
        }
        compactGenerators[before].set(after);
        covered.set(after);
        covered |= reachable[after];
      }
    }

    Vector<BitVector<uint64_t, allocator>, allocator> predecessors{m_alloc};
    Vector<BitVector<uint64_t, allocator>, allocator> deltaReachable{m_alloc};
    Vector<BitVector<uint64_t, allocator>, allocator> deltaPredecessors{
        m_alloc};
    predecessors.reserve(nodeCount);
    deltaReachable.reserve(nodeCount);
    deltaPredecessors.reserve(nodeCount);
    for (std::size_t node = 0; node < nodeCount; ++node) {
      predecessors.emplace_back(nodeCount, m_alloc);
      deltaReachable.emplace_back(nodeCount, m_alloc);
      deltaPredecessors.emplace_back(nodeCount, m_alloc);
    }
    std::size_t pairCount = 0;
    std::size_t deltaPairCount = 0;
    for (std::size_t before = 0; before < nodeCount; ++before) {
      pairCount += reachable[before].count();
      reachable[before].for_each_set_bit(
          [&](std::size_t after) { predecessors[after].set(before); });
      for (std::size_t wordIndex = 0;
           wordIndex < reachable[before].word_count(); ++wordIndex) {
        uint64_t newPairs = reachable[before].word(wordIndex);
        if (before < previous.size() &&
            wordIndex < previous[before].word_count()) {
          newPairs &= ~previous[before].word(wordIndex);
        }
        while (newPairs != 0) {
          const std::size_t bit = std::countr_zero(newPairs);
          const std::size_t after = wordIndex * 64 + bit;
          deltaReachable[before].set(after);
          deltaPredecessors[after].set(before);
          ++deltaPairCount;
          newPairs &= newPairs - 1;
        }
      }
    }
    closure.reachable = std::move(reachable);
    closure.predecessors = std::move(predecessors);
    closure.generators = std::move(compactGenerators);
    closure.deltaReachable = std::move(deltaReachable);
    closure.deltaPredecessors = std::move(deltaPredecessors);
    closure.reachablePairCount = pairCount;
    closure.deltaPairCount = deltaPairCount;
    return true;
  }

  [[nodiscard]] bool partial_order_contains(uint32_t predicateId,
                                            Constant before,
                                            Constant after) const noexcept {
    const PartialOrderClosure &closure = m_partialOrderClosures[predicateId];
    const uint32_t beforeNode = partial_order_node_index(closure, before);
    const uint32_t afterNode = partial_order_node_index(closure, after);
    return beforeNode != noTuple && afterNode != noTuple &&
           closure.reachable[beforeNode].test(afterNode);
  }

  std::generator<std::array<Constant, 2>>
  partial_order_query_answers(uint32_t predicateId,
                              const AtomArguments &arguments) const {
    assert(arguments.size() == 2);
    const PartialOrderClosure &closure = m_partialOrderClosures[predicateId];
    const bool beforeBound = arguments[0].isConstant();
    const bool afterBound = arguments[1].isConstant();

    if (beforeBound && afterBound) {
      const Constant before = arguments[0].constant();
      const Constant after = arguments[1].constant();
      if (partial_order_contains(predicateId, before, after)) {
        co_yield std::array{before, after};
      }
      co_return;
    }

    if (beforeBound) {
      const uint32_t beforeNode =
          partial_order_node_index(closure, arguments[0].constant());
      if (beforeNode == noTuple) {
        co_return;
      }
      const std::size_t beforeIndex = beforeNode;
      const BitVector<uint64_t, allocator> &row =
          closure.reachable[beforeIndex];
      for (std::size_t wordIndex = 0; wordIndex < row.word_count();
           ++wordIndex) {
        uint64_t word = row.word(wordIndex);
        while (word != 0) {
          const std::size_t bit = std::countr_zero(word);
          const std::size_t afterIndex = wordIndex * 64 + bit;
          co_yield std::array{closure.nodes[beforeIndex],
                              closure.nodes[afterIndex]};
          word &= word - 1;
        }
      }
      co_return;
    }

    if (afterBound) {
      const uint32_t afterNode =
          partial_order_node_index(closure, arguments[1].constant());
      if (afterNode == noTuple) {
        co_return;
      }
      const std::size_t afterIndex = afterNode;
      const BitVector<uint64_t, allocator> &row =
          closure.predecessors[afterIndex];
      for (std::size_t wordIndex = 0; wordIndex < row.word_count();
           ++wordIndex) {
        uint64_t word = row.word(wordIndex);
        while (word != 0) {
          const std::size_t bit = std::countr_zero(word);
          const std::size_t beforeIndex = wordIndex * 64 + bit;
          co_yield std::array{closure.nodes[beforeIndex],
                              closure.nodes[afterIndex]};
          word &= word - 1;
        }
      }
      co_return;
    }

    for (std::size_t beforeIndex = 0; beforeIndex < closure.nodes.size();
         ++beforeIndex) {
      const BitVector<uint64_t, allocator> &row =
          closure.reachable[beforeIndex];
      for (std::size_t wordIndex = 0; wordIndex < row.word_count();
           ++wordIndex) {
        uint64_t word = row.word(wordIndex);
        while (word != 0) {
          const std::size_t bit = std::countr_zero(word);
          const std::size_t afterIndex = wordIndex * 64 + bit;
          co_yield std::array{closure.nodes[beforeIndex],
                              closure.nodes[afterIndex]};
          word &= word - 1;
        }
      }
    }
  }

  template <typename Visitor>
  void visit_partial_order(uint32_t predicateId, const AtomInfo &atom,
                           const Binding &binding, Visitor &&visitor,
                           bool deltaOnly = false) const {
    assert(atom.arguments.size() == 2);
    const PartialOrderClosure &closure = m_partialOrderClosures[predicateId];
    const auto &reachable =
        deltaOnly ? closure.deltaReachable : closure.reachable;
    const auto &predecessors =
        deltaOnly ? closure.deltaPredecessors : closure.predecessors;
    const Term before = resolve(atom.arguments[0], binding);
    const Term after = resolve(atom.arguments[1], binding);

    const auto visit = [&](std::size_t beforeIndex, std::size_t afterIndex) {
      const std::array tuple{closure.nodes[beforeIndex],
                             closure.nodes[afterIndex]};
      visitor(span<const Constant>{tuple});
    };

    if (before.isConstant() && after.isConstant()) {
      const uint32_t beforeNode =
          partial_order_node_index(closure, before.constant());
      const uint32_t afterNode =
          partial_order_node_index(closure, after.constant());
      if (beforeNode != noTuple && afterNode != noTuple &&
          reachable[beforeNode].test(afterNode)) {
        visit(beforeNode, afterNode);
      }
      return;
    }

    if (before.isConstant()) {
      const uint32_t beforeNode =
          partial_order_node_index(closure, before.constant());
      if (beforeNode == noTuple) {
        return;
      }
      reachable[beforeNode].for_each_set_bit(
          [&](std::size_t afterIndex) { visit(beforeNode, afterIndex); });
      return;
    }

    if (after.isConstant()) {
      const uint32_t afterNode =
          partial_order_node_index(closure, after.constant());
      if (afterNode == noTuple) {
        return;
      }
      predecessors[afterNode].for_each_set_bit(
          [&](std::size_t beforeIndex) { visit(beforeIndex, afterNode); });
      return;
    }

    for (std::size_t beforeIndex = 0; beforeIndex < closure.nodes.size();
         ++beforeIndex) {
      reachable[beforeIndex].for_each_set_bit(
          [&](std::size_t afterIndex) { visit(beforeIndex, afterIndex); });
    }
  }

  [[nodiscard]] static bool
  bitsets_intersect(const BitVector<uint64_t, allocator> &lhs,
                    const BitVector<uint64_t, allocator> &rhs) noexcept {
    assert(lhs.size() == rhs.size());
    for (std::size_t word = 0; word < lhs.word_count(); ++word) {
      if ((lhs.word(word) & rhs.word(word)) != 0) {
        return true;
      }
    }
    return false;
  }

  void materialize_cover(PredicateInfo &predicate) {
    const uint32_t sourceId = static_cast<uint32_t>(predicate.primarySource);
    const PredicateInfo &source = m_predicateInfos[sourceId];
    assert(source.kind == PredicateKind::partialOrder);
    assert(relation_ready(source));
    (void)source;
    const PartialOrderClosure &closure = m_partialOrderClosures[sourceId];

    for (std::size_t before = 0; before < closure.nodes.size(); ++before) {
      closure.generators[before].for_each_set_bit([&](std::size_t after) {
        if (bitsets_intersect(closure.reachable[before],
                              closure.predecessors[after])) {
          return;
        }
        const std::array tuple{closure.nodes[before], closure.nodes[after]};
        (void)insert_tuple(predicate.materialized, tuple);
      });
    }
  }

  [[nodiscard]] bool comparable(const PartialOrderClosure &closure,
                                Constant lhs, Constant rhs) const noexcept {
    const uint32_t lhsNode = partial_order_node_index(closure, lhs);
    const uint32_t rhsNode = partial_order_node_index(closure, rhs);
    if (lhsNode == noTuple || rhsNode == noTuple) {
      return false;
    }
    return closure.reachable[lhsNode].test(rhsNode) ||
           closure.reachable[rhsNode].test(lhsNode);
  }

  void materialize_unique_cover(PredicateInfo &predicate) {
    const uint32_t orderId = static_cast<uint32_t>(predicate.primarySource);
    const uint32_t comparabilityId =
        static_cast<uint32_t>(predicate.secondarySource);
    const PredicateInfo &order = m_predicateInfos[orderId];
    const PredicateInfo &comparabilityOrder = m_predicateInfos[comparabilityId];
    assert(order.kind == PredicateKind::partialOrder);
    assert(comparabilityOrder.kind == PredicateKind::partialOrder);
    assert(relation_ready(order));
    assert(relation_ready(comparabilityOrder));
    (void)order;
    (void)comparabilityOrder;
    const PartialOrderClosure &closure = m_partialOrderClosures[orderId];
    const PartialOrderClosure &comparabilityClosure =
        m_partialOrderClosures[comparabilityId];
    const std::size_t nodeCount = closure.nodes.size();
    Vector<BitVector<uint64_t, allocator>, allocator> successors{m_alloc};
    Vector<BitVector<uint64_t, allocator>, allocator> predecessors{m_alloc};
    successors.reserve(nodeCount);
    predecessors.reserve(nodeCount);
    for (std::size_t node = 0; node < nodeCount; ++node) {
      successors.emplace_back(nodeCount, m_alloc);
      predecessors.emplace_back(nodeCount, m_alloc);
    }

    for (std::size_t before = 0; before < nodeCount; ++before) {
      closure.generators[before].for_each_set_bit([&](std::size_t after) {
        if (bitsets_intersect(closure.reachable[before],
                              closure.predecessors[after])) {
          return;
        }
        successors[before].set(after);
        predecessors[after].set(before);
      });
    }

    for (std::size_t before = 0; before < nodeCount; ++before) {
      successors[before].for_each_set_bit([&](std::size_t after) {
        bool ambiguous = false;
        successors[before].for_each_set_bit([&](std::size_t other) {
          if (other != after &&
              comparable(comparabilityClosure, closure.nodes[after],
                         closure.nodes[other])) {
            ambiguous = true;
          }
        });
        if (ambiguous) {
          return;
        }
        predecessors[after].for_each_set_bit([&](std::size_t other) {
          if (other != before &&
              comparable(comparabilityClosure, closure.nodes[before],
                         closure.nodes[other])) {
            ambiguous = true;
          }
        });
        if (!ambiguous) {
          const std::array tuple{closure.nodes[before], closure.nodes[after]};
          (void)insert_tuple(predicate.materialized, tuple);
        }
      });
    }
  }

  [[nodiscard]] static bool
  is_virtual_interval(const PredicateInfo &predicate) noexcept {
    return predicate.kind == PredicateKind::intervalIntersects &&
           (predicate.relatedRules.empty() || predicate.inferredPlan) &&
           predicate.assertions.empty();
  }

  void ensure_virtual_selection(PredicateInfo &predicate) {
    assert(is_virtual_interval(predicate));
    if (predicate.virtualSelectionValid) {
      return;
    }
    const uint32_t orderId = static_cast<uint32_t>(predicate.primarySource);
    const uint32_t elementsId =
        static_cast<uint32_t>(predicate.secondarySource);
    const PartialOrderClosure &closure = m_partialOrderClosures[orderId];
    const PredicateInfo &elements = m_predicateInfos[elementsId];
    assert(relation_ready(m_predicateInfos[orderId]));
    assert(relation_ready(elements));
    predicate.virtualSelection =
        BitVector<uint64_t, allocator>{closure.nodes.size(), m_alloc};
    const Relation &selectedElements = evaluation_relation(elements);
    for (std::size_t index = 0; index < selectedElements.size(); ++index) {
      const Constant element =
          selectedElements.tuple(index)[predicate.secondaryArgument];
      const uint32_t node = partial_order_node_index(closure, element);
      if (node != noTuple) {
        predicate.virtualSelection.set(node);
      }
    }
    predicate.virtualSelectionValid = true;
  }

  [[nodiscard]] bool interval_intersects_contains(PredicateInfo &predicate,
                                                  Constant before,
                                                  Constant after) {
    assert(is_virtual_interval(predicate));
    ensure_virtual_selection(predicate);
    const uint32_t orderId = static_cast<uint32_t>(predicate.primarySource);
    const PartialOrderClosure &closure = m_partialOrderClosures[orderId];
    const uint32_t beforeNode = partial_order_node_index(closure, before);
    const uint32_t afterNode = partial_order_node_index(closure, after);
    if (beforeNode == noTuple || afterNode == noTuple) {
      return false;
    }
    const BitVector<uint64_t, allocator> &successors =
        closure.reachable[beforeNode];
    const BitVector<uint64_t, allocator> &predecessors =
        closure.predecessors[afterNode];
    for (std::size_t word = 0; word < successors.word_count(); ++word) {
      if ((successors.word(word) & predecessors.word(word) &
           predicate.virtualSelection.word(word)) != 0) {
        return true;
      }
    }
    return false;
  }

  void materialize_interval_intersects(PredicateInfo &predicate) {
    const uint32_t orderId = static_cast<uint32_t>(predicate.primarySource);
    const uint32_t elementsId =
        static_cast<uint32_t>(predicate.secondarySource);
    const PredicateInfo &order = m_predicateInfos[orderId];
    const PredicateInfo &elements = m_predicateInfos[elementsId];
    assert(order.kind == PredicateKind::partialOrder);
    assert(relation_ready(order));
    assert(relation_ready(elements));
    (void)order;
    const PartialOrderClosure &closure = m_partialOrderClosures[orderId];
    const Relation &selectedElements = evaluation_relation(elements);
    const std::size_t nodeCount = closure.nodes.size();
    BitVector<uint64_t, allocator> selected(nodeCount, m_alloc);
    for (std::size_t index = 0; index < selectedElements.size(); ++index) {
      const Constant element =
          selectedElements.tuple(index)[predicate.secondaryArgument];
      const uint32_t node = partial_order_node_index(closure, element);
      if (node != noTuple) {
        selected.set(node);
      }
    }

    BitVector<uint64_t, allocator> afters(nodeCount, m_alloc);
    for (std::size_t before = 0; before < nodeCount; ++before) {
      afters.reset_all();
      selected.for_each_set_bit([&](std::size_t middle) {
        if (closure.reachable[before].test(middle)) {
          afters |= closure.reachable[middle];
        }
      });
      afters.for_each_set_bit([&](std::size_t after) {
        const std::array tuple{closure.nodes[before], closure.nodes[after]};
        (void)insert_tuple(predicate.materialized, tuple);
      });
    }
  }

  void materialize_specialized(PredicateInfo &predicate) {
    switch (predicate.kind) {
    case PredicateKind::cover:
      materialize_cover(predicate);
      return;
    case PredicateKind::uniqueCover:
      materialize_unique_cover(predicate);
      return;
    case PredicateKind::intervalIntersects:
      materialize_interval_intersects(predicate);
      return;
    case PredicateKind::ordinary:
    case PredicateKind::partialOrder:
    case PredicateKind::between:
      return;
    }
  }

  void materialize(Predicate predicate) {
    const uint32_t root = static_cast<uint32_t>(detail::get_id(predicate));
    if (relation_ready(m_predicateInfos[root])) {
      return;
    }

    const std::size_t predicateCount = m_predicateInfos.size();
    Vector<uint8_t, allocator> required(predicateCount, uint8_t{0}, m_alloc);
    Vector<uint32_t, allocator> stack{m_alloc};
    stack.push_back(root);
    while (!stack.empty()) {
      const uint32_t current = stack.back();
      stack.pop_back();
      if (required[current] != 0) {
        continue;
      }
      required[current] = 1;
      const PredicateInfo &info = m_predicateInfos[current];
      if (relation_ready(info)) {
        continue;
      }
      if (info.kind == PredicateKind::cover ||
          info.kind == PredicateKind::uniqueCover ||
          info.kind == PredicateKind::intervalIntersects) {
        stack.push_back(static_cast<uint32_t>(info.primarySource));
        if (info.kind == PredicateKind::uniqueCover ||
            info.kind == PredicateKind::intervalIntersects) {
          stack.push_back(static_cast<uint32_t>(info.secondarySource));
        }
        if (physical_plan_replaces_rules(info)) {
          continue;
        }
      }
      for (const uint64_t ruleId : info.relatedRules) {
        const RuleInfo &rule = m_rules[ruleId];
        for (const AtomInfo &atom : rule.body) {
          stack.push_back(
              static_cast<uint32_t>(detail::get_id(atom.predicate)));
        }
        for (const AtomInfo &atom : rule.negativeBody) {
          const uint32_t negativeId =
              static_cast<uint32_t>(detail::get_id(atom.predicate));
          const PredicateInfo &negative = m_predicateInfos[negativeId];
          if (is_virtual_interval(negative)) {
            stack.push_back(static_cast<uint32_t>(negative.primarySource));
            stack.push_back(static_cast<uint32_t>(negative.secondarySource));
          } else {
            stack.push_back(negativeId);
          }
        }
      }
    }

    uint32_t maximumStratum = 0;
    for (uint32_t id = 0; id < predicateCount; ++id) {
      if (required[id] != 0) {
        maximumStratum = std::max(maximumStratum, m_predicateInfos[id].stratum);
      }
    }

    for (uint32_t stratum = 0; stratum <= maximumStratum; ++stratum) {
      if (!materialize_stratum(stratum, required)) {
        PredicateInfo &failed = m_predicateInfos[m_failedPlan];
        assert(failed.inferredPlan);
        failed.rejectedPlanVersion = m_programVersion;
        m_failedPlan = std::numeric_limits<uint32_t>::max();
        refresh_physical_plans();
        const bool stratified = recompute_strata();
        assert(stratified);
        (void)stratified;
        invalidate_materializations();
        materialize(predicate);
        return;
      }
    }

    m_predicateInfos[root].lastAccess = ++m_cacheClock;
    recompute_cache_usage();
  }

  [[nodiscard]] bool materialize_stratum(uint32_t stratum,
                                         span<const uint8_t> required) {
    const std::size_t predicateCount = m_predicateInfos.size();
    bool hasMissing = false;
    for (uint32_t id = 0; id < predicateCount; ++id) {
      const PredicateInfo &info = m_predicateInfos[id];
      hasMissing |=
          required[id] != 0 && info.stratum == stratum && !relation_ready(info);
    }
    if (!hasMissing) {
      return true;
    }

    Vector<Relation, allocator> currentDeltas{m_alloc};
    Vector<Relation, allocator> nextDeltas{m_alloc};
    Vector<Relation, allocator> closureSeeds{m_alloc};
    Vector<uint8_t, allocator> hasTransitiveClosure(predicateCount, uint8_t{0},
                                                    m_alloc);
    currentDeltas.reserve(predicateCount);
    nextDeltas.reserve(predicateCount);
    closureSeeds.reserve(predicateCount);
    for (std::size_t id = 0; id < predicateCount; ++id) {
      const uint32_t arity = m_predicateInfos[id].arity;
      currentDeltas.push_back(Relation{m_alloc, true, arity});
      nextDeltas.push_back(Relation{m_alloc, true, arity});
      closureSeeds.push_back(Relation{m_alloc, true, arity});
      if (m_predicateInfos[id].kind == PredicateKind::partialOrder) {
        continue;
      }
      for (const uint64_t ruleId : m_predicateInfos[id].relatedRules) {
        if (is_transitive_closure(m_rules[ruleId])) {
          hasTransitiveClosure[id] = 1;
          break;
        }
      }
    }

    for (uint32_t id = 0; id < predicateCount; ++id) {
      PredicateInfo &info = m_predicateInfos[id];
      if (required[id] == 0 || info.stratum != stratum) {
        continue;
      }
      const bool wasReady = relation_ready(info);
      if (!wasReady) {
        clear_relation(info.materialized);
        if (info.kind == PredicateKind::partialOrder) {
          m_partialOrderClosures[id] = PartialOrderClosure{m_alloc};
        }
        for (uint32_t index = 0; index < info.assertions.size(); ++index) {
          const span<const Constant> tuple = info.assertions.tuple(index);
          (void)insert_tuple(info.materialized, tuple);
          if (hasTransitiveClosure[id] != 0) {
            (void)insert_tuple(closureSeeds[id], tuple);
          }
        }
        materialize_specialized(info);
      }
      if (wasReady) {
        continue;
      }
      if (info.kind == PredicateKind::partialOrder && !info.materializedValid) {
        if (!expand_partial_order(m_partialOrderClosures[id], info.assertions,
                                  info.inferredPlan)) {
          m_failedPlan = id;
          return false;
        }
      } else {
        const Relation &evaluated = evaluation_relation(info);
        for (uint32_t index = 0; index < evaluated.size(); ++index) {
          (void)insert_tuple(currentDeltas[id], evaluated.tuple(index));
        }
      }
    }

    for (uint32_t id = 0; id < predicateCount; ++id) {
      PredicateInfo &head = m_predicateInfos[id];
      if (required[id] == 0 || head.stratum != stratum ||
          head.materializedValid || physical_plan_replaces_rules(head)) {
        continue;
      }
      for (const uint64_t ruleId : head.relatedRules) {
        const RuleInfo &rule = m_rules[ruleId];
        const bool hasUnreadySameStratumBody =
            std::ranges::any_of(rule.body, [&](const AtomInfo &atom) {
              const PredicateInfo &body =
                  m_predicateInfos[detail::get_id(atom.predicate)];
              return body.stratum == stratum && !relation_ready(body);
            });
        if (!hasUnreadySameStratumBody) {
          Relation *seedOutput =
              hasTransitiveClosure[id] != 0 ? &closureSeeds[id] : nullptr;
          evaluate_rule(rule, noDelta, currentDeltas, nextDeltas[id],
                        seedOutput);
        }
      }
    }

    while (has_delta(currentDeltas, stratum, required)) {
      for (uint32_t id = 0; id < predicateCount; ++id) {
        PredicateInfo &head = m_predicateInfos[id];
        if (required[id] == 0 || head.stratum != stratum ||
            head.materializedValid || physical_plan_replaces_rules(head)) {
          continue;
        }
        for (const uint64_t ruleId : head.relatedRules) {
          const RuleInfo &rule = m_rules[ruleId];
          if (head.kind == PredicateKind::partialOrder &&
              (is_transitive_closure(rule) ||
               (head.inferredPlan && is_dag_transitive_closure(rule)))) {
            continue;
          }
          if (is_transitive_closure(rule)) {
            if (predicate_has_delta(currentDeltas, id)) {
              evaluate_rule(rule, rule.transitiveDeltaBody, currentDeltas,
                            nextDeltas[id], nullptr,
                            SourceOverride{.bodyIndex = rule.transitiveSeedBody,
                                           .relation = &closureSeeds[id]});
            }
            continue;
          }
          for (std::size_t bodyIndex = 0; bodyIndex < rule.body.size();
               ++bodyIndex) {
            const uint32_t bodyId = static_cast<uint32_t>(
                detail::get_id(rule.body[bodyIndex].predicate));
            if (m_predicateInfos[bodyId].stratum != stratum ||
                !predicate_has_delta(currentDeltas, bodyId)) {
              continue;
            }
            Relation *seedOutput =
                hasTransitiveClosure[id] != 0 ? &closureSeeds[id] : nullptr;
            evaluate_rule(rule, bodyIndex, currentDeltas, nextDeltas[id],
                          seedOutput);
          }
        }
      }

      for (uint32_t id = 0; id < predicateCount; ++id) {
        PredicateInfo &info = m_predicateInfos[id];
        if (required[id] == 0 || info.stratum != stratum) {
          clear_relation(currentDeltas[id]);
          clear_relation(nextDeltas[id]);
          continue;
        }
        clear_relation(currentDeltas[id]);
        if (info.kind == PredicateKind::partialOrder &&
            !info.materializedValid) {
          for (uint32_t index = 0; index < nextDeltas[id].size(); ++index) {
            const span<const Constant> tuple = nextDeltas[id].tuple(index);
            (void)insert_tuple(info.materialized, tuple);
          }
          if (!expand_partial_order(m_partialOrderClosures[id], nextDeltas[id],
                                    info.inferredPlan)) {
            m_failedPlan = id;
            return false;
          }
        } else {
          for (uint32_t index = 0; index < nextDeltas[id].size(); ++index) {
            const span<const Constant> tuple = nextDeltas[id].tuple(index);
            if (insert_tuple(info.materialized, tuple)) {
              (void)insert_tuple(currentDeltas[id], tuple);
            }
          }
        }
        clear_relation(nextDeltas[id]);
      }
    }

    // Base rules can produce the first delta when a stratum has no asserted
    // tuples, so drain it once after the initial loop as well.
    bool baseDelta = false;
    for (uint32_t id = 0; id < predicateCount; ++id) {
      const PredicateInfo &info = m_predicateInfos[id];
      baseDelta |= required[id] != 0 && info.stratum == stratum &&
                   predicate_has_pending(nextDeltas, id);
    }
    while (baseDelta) {
      for (uint32_t id = 0; id < predicateCount; ++id) {
        PredicateInfo &info = m_predicateInfos[id];
        clear_relation(currentDeltas[id]);
        if (required[id] == 0 || info.stratum != stratum) {
          clear_relation(nextDeltas[id]);
          continue;
        }
        if (info.kind == PredicateKind::partialOrder &&
            !info.materializedValid) {
          for (uint32_t index = 0; index < nextDeltas[id].size(); ++index) {
            const span<const Constant> tuple = nextDeltas[id].tuple(index);
            (void)insert_tuple(info.materialized, tuple);
          }
          if (!expand_partial_order(m_partialOrderClosures[id], nextDeltas[id],
                                    info.inferredPlan)) {
            m_failedPlan = id;
            return false;
          }
        } else {
          for (uint32_t index = 0; index < nextDeltas[id].size(); ++index) {
            const span<const Constant> tuple = nextDeltas[id].tuple(index);
            if (insert_tuple(info.materialized, tuple)) {
              (void)insert_tuple(currentDeltas[id], tuple);
            }
          }
        }
        clear_relation(nextDeltas[id]);
      }

      for (uint32_t id = 0; id < predicateCount; ++id) {
        PredicateInfo &head = m_predicateInfos[id];
        if (required[id] == 0 || head.stratum != stratum ||
            head.materializedValid || physical_plan_replaces_rules(head)) {
          continue;
        }
        for (const uint64_t ruleId : head.relatedRules) {
          const RuleInfo &rule = m_rules[ruleId];
          if (head.kind == PredicateKind::partialOrder &&
              (is_transitive_closure(rule) ||
               (head.inferredPlan && is_dag_transitive_closure(rule)))) {
            continue;
          }
          if (is_transitive_closure(rule)) {
            if (predicate_has_delta(currentDeltas, id)) {
              evaluate_rule(rule, rule.transitiveDeltaBody, currentDeltas,
                            nextDeltas[id], nullptr,
                            SourceOverride{.bodyIndex = rule.transitiveSeedBody,
                                           .relation = &closureSeeds[id]});
            }
            continue;
          }
          for (std::size_t bodyIndex = 0; bodyIndex < rule.body.size();
               ++bodyIndex) {
            const uint32_t bodyId = static_cast<uint32_t>(
                detail::get_id(rule.body[bodyIndex].predicate));
            if (m_predicateInfos[bodyId].stratum == stratum &&
                predicate_has_delta(currentDeltas, bodyId)) {
              Relation *seedOutput =
                  hasTransitiveClosure[id] != 0 ? &closureSeeds[id] : nullptr;
              evaluate_rule(rule, bodyIndex, currentDeltas, nextDeltas[id],
                            seedOutput);
            }
          }
        }
      }

      baseDelta = false;
      for (uint32_t id = 0; id < predicateCount; ++id) {
        const PredicateInfo &info = m_predicateInfos[id];
        baseDelta |= required[id] != 0 && info.stratum == stratum &&
                     predicate_has_pending(nextDeltas, id);
      }
    }

    for (uint32_t id = 0; id < predicateCount; ++id) {
      PredicateInfo &info = m_predicateInfos[id];
      if (required[id] != 0 && info.stratum == stratum &&
          !relation_ready(info)) {
        if (info.kind == PredicateKind::partialOrder) {
          PartialOrderClosure &closure = m_partialOrderClosures[id];
          closure.deltaReachable =
              Vector<BitVector<uint64_t, allocator>, allocator>{m_alloc};
          closure.deltaPredecessors =
              Vector<BitVector<uint64_t, allocator>, allocator>{m_alloc};
          closure.pendingGenerators =
              Vector<BitVector<uint64_t, allocator>, allocator>{m_alloc};
          closure.deltaPairCount = 0;
          closure.pendingPairCount = 0;
          info.specializedUsage = partial_order_usage(closure);
        }
        info.materializedValid = true;
        info.lastAccess = ++m_cacheClock;
      }
    }
    return true;
  }

  [[nodiscard]] bool has_delta(const Vector<Relation, allocator> &deltas,
                               uint32_t stratum,
                               span<const uint8_t> required) const {
    for (uint32_t id = 0; id < deltas.size(); ++id) {
      if (required[id] != 0 && m_predicateInfos[id].stratum == stratum &&
          predicate_has_delta(deltas, id)) {
        return true;
      }
    }
    return false;
  }

  [[nodiscard]] bool
  predicate_has_delta(const Vector<Relation, allocator> &deltas,
                      uint32_t predicateId) const noexcept {
    return m_predicateInfos[predicateId].kind == PredicateKind::partialOrder
               ? m_partialOrderClosures[predicateId].deltaPairCount != 0
               : !deltas[predicateId].empty();
  }

  [[nodiscard]] bool
  predicate_has_pending(const Vector<Relation, allocator> &deltas,
                        uint32_t predicateId) const noexcept {
    return m_predicateInfos[predicateId].kind == PredicateKind::partialOrder
               ? m_partialOrderClosures[predicateId].pendingPairCount != 0
               : !deltas[predicateId].empty();
  }

  [[nodiscard]] bool evaluate_partial_order_filter_rule(const RuleInfo &rule) {
    if (!rule.negativeBody.empty() || rule.head.arguments.size() != 2 ||
        rule.body.size() != 3 || !rule.head.arguments[0].isVariable() ||
        !rule.head.arguments[1].isVariable() ||
        rule.head.arguments[0].variable() ==
            rule.head.arguments[1].variable()) {
      return false;
    }

    const uint32_t headId =
        static_cast<uint32_t>(detail::get_id(rule.head.predicate));
    if (m_predicateInfos[headId].kind != PredicateKind::partialOrder) {
      return false;
    }

    std::size_t orderBody = noDelta;
    const auto sameArguments = [](const AtomArguments &lhs,
                                  const AtomArguments &rhs) noexcept {
      if (lhs.size() != rhs.size()) {
        return false;
      }
      for (std::size_t index = 0; index < lhs.size(); ++index) {
        if (lhs[index].isConstant() != rhs[index].isConstant()) {
          return false;
        }
        if (lhs[index].isConstant()
                ? lhs[index].constant() != rhs[index].constant()
                : lhs[index].variable() != rhs[index].variable()) {
          return false;
        }
      }
      return true;
    };
    for (std::size_t index = 0; index < rule.body.size(); ++index) {
      const AtomInfo &atom = rule.body[index];
      const uint32_t predicateId =
          static_cast<uint32_t>(detail::get_id(atom.predicate));
      if (m_predicateInfos[predicateId].kind == PredicateKind::partialOrder &&
          sameArguments(atom.arguments, rule.head.arguments)) {
        if (orderBody != noDelta) {
          return false;
        }
        orderBody = index;
      }
    }
    if (orderBody == noDelta) {
      return false;
    }

    const AtomInfo *selectors[2]{};
    std::size_t selectorCount = 0;
    for (std::size_t index = 0; index < rule.body.size(); ++index) {
      if (index != orderBody) {
        selectors[selectorCount++] = &rule.body[index];
      }
    }
    if (selectors[0]->predicate != selectors[1]->predicate ||
        selectors[0]->arguments.size() != selectors[1]->arguments.size()) {
      return false;
    }

    const Variable beforeVariable = rule.head.arguments[0].variable();
    const Variable afterVariable = rule.head.arguments[1].variable();
    const AtomInfo *left = selectors[0];
    const AtomInfo *right = selectors[1];
    std::size_t endpointPosition = noDelta;
    const auto findEndpoint = [&](const AtomInfo &lhs,
                                  const AtomInfo &rhs) noexcept {
      for (std::size_t position = 0; position < lhs.arguments.size();
           ++position) {
        if (lhs.arguments[position].isVariable() &&
            rhs.arguments[position].isVariable() &&
            lhs.arguments[position].variable() == beforeVariable &&
            rhs.arguments[position].variable() == afterVariable) {
          return position;
        }
      }
      return noDelta;
    };
    endpointPosition = findEndpoint(*left, *right);
    if (endpointPosition == noDelta) {
      std::swap(left, right);
      endpointPosition = findEndpoint(*left, *right);
    }
    if (endpointPosition == noDelta) {
      return false;
    }

    InplaceVector<std::size_t, detail::MAX_ARITY> sharedPositions;
    InplaceVector<Variable, detail::MAX_ARITY> sharedVariables;
    for (std::size_t position = 0; position < left->arguments.size();
         ++position) {
      const Term lhs = left->arguments[position];
      const Term rhs = right->arguments[position];
      if (position == endpointPosition) {
        continue;
      }
      if (lhs.isConstant() && rhs.isConstant()) {
        continue;
      }
      if (!lhs.isVariable() || !rhs.isVariable() ||
          lhs.variable() != rhs.variable() ||
          lhs.variable() == beforeVariable || lhs.variable() == afterVariable ||
          std::ranges::find(sharedVariables, lhs.variable()) !=
              sharedVariables.end()) {
        return false;
      }
      sharedPositions.push_back(position);
      sharedVariables.push_back(lhs.variable());
    }

    const uint32_t orderId =
        static_cast<uint32_t>(detail::get_id(rule.body[orderBody].predicate));
    const PartialOrderClosure &order = m_partialOrderClosures[orderId];
    const PredicateInfo &selectorInfo =
        m_predicateInfos[detail::get_id(left->predicate)];
    if (selectorInfo.kind == PredicateKind::partialOrder) {
      return false;
    }
    const Relation &selectorRelation = evaluation_relation(selectorInfo);
    Vector<PartialOrderFilterGroup, allocator> groups{m_alloc};
    HashMap<uint64_t, uint32_t, std::hash<uint64_t>, std::equal_to<uint64_t>,
            allocator>
        groupIndices{m_alloc};

    const auto constantsMatch = [](const AtomInfo &atom,
                                   span<const Constant> tuple) noexcept {
      for (std::size_t position = 0; position < atom.arguments.size();
           ++position) {
        if (atom.arguments[position].isConstant() &&
            atom.arguments[position].constant() != tuple[position]) {
          return false;
        }
      }
      return true;
    };
    for (uint32_t tupleIndex = 0; tupleIndex < selectorRelation.size();
         ++tupleIndex) {
      const span<const Constant> tuple = selectorRelation.tuple(tupleIndex);
      const bool matchesLeft = constantsMatch(*left, tuple);
      const bool matchesRight = constantsMatch(*right, tuple);
      if (!matchesLeft && !matchesRight) {
        continue;
      }
      const uint32_t node =
          partial_order_node_index(order, tuple[endpointPosition]);
      if (node == noTuple) {
        continue;
      }

      uint64_t groupHash = mix_hash(sharedPositions.size());
      InplaceVector<Constant, detail::MAX_ARITY> sharedValues;
      for (const std::size_t position : sharedPositions) {
        sharedValues.push_back(tuple[position]);
        groupHash =
            combine_hash(groupHash, mix_hash(detail::get_id(tuple[position])));
      }
      auto groupEntry = groupIndices.find(groupHash);
      uint32_t groupIndex = 0;
      if (groupEntry == groupIndices.end()) {
        groupIndex = static_cast<uint32_t>(groups.size());
        groups.emplace_back(order.nodes.size(), m_alloc);
        groups.back().sharedValues = sharedValues;
        (void)groupIndices.try_emplace(groupHash, groupIndex);
      } else {
        groupIndex = (*groupEntry).second;
        if (!std::ranges::equal(groups[groupIndex].sharedValues,
                                sharedValues)) {
          return false;
        }
      }
      if (matchesLeft) {
        groups[groupIndex].left.set(node);
      }
      if (matchesRight) {
        groups[groupIndex].right.set(node);
      }
    }

    PartialOrderClosure &head = m_partialOrderClosures[headId];
    bool aligned = true;
    for (std::size_t node = 0; node < order.nodes.size(); ++node) {
      aligned &= partial_order_node(head, order.nodes[node]) == node;
    }

    for (const PartialOrderFilterGroup &group : groups) {
      group.left.for_each_set_bit([&](std::size_t before) {
        if (!aligned) {
          order.reachable[before].for_each_set_bit([&](std::size_t after) {
            if (group.right.test(after)) {
              queue_partial_order_edge(headId, order.nodes[before],
                                       order.nodes[after]);
            }
          });
          return;
        }
        BitVector<uint64_t, allocator> &pending =
            head.pendingGenerators[before];
        for (std::size_t word = 0; word < group.right.word_count(); ++word) {
          const uint64_t candidates =
              order.reachable[before].word(word) & group.right.word(word);
          const uint64_t newlyPending = candidates & ~pending.word(word) &
                                        ~head.reachable[before].word(word);
          if (newlyPending == 0) {
            continue;
          }
          pending.set_word(word, pending.word(word) | newlyPending);
          head.pendingPairCount += std::popcount(newlyPending);
        }
      });
    }
    return true;
  }

  void evaluate_rule(const RuleInfo &rule, std::size_t deltaBodyIndex,
                     const Vector<Relation, allocator> &deltas,
                     Relation &output, Relation *seedOutput = nullptr,
                     SourceOverride sourceOverride = {}) {
    if (seedOutput == nullptr && sourceOverride.bodyIndex == noDelta &&
        evaluate_partial_order_filter_rule(rule)) {
      return;
    }
    Vector<uint32_t, allocator> order =
        plan_join(rule, deltaBodyIndex, deltas, sourceOverride);
    Binding binding{m_alloc};
    std::size_t scratchCapacity = rule.head.arguments.size();
    for (const AtomInfo &negative : rule.negativeBody) {
      scratchCapacity = std::max(scratchCapacity, negative.arguments.size());
    }
    Vector<Constant, allocator> tupleScratch{m_alloc};
    tupleScratch.reserve(scratchCapacity);
    join_rule(rule, order, 0, deltaBodyIndex, deltas, binding, output,
              seedOutput, sourceOverride, tupleScratch);
  }

  [[nodiscard]] Vector<uint32_t, allocator>
  plan_join(const RuleInfo &rule, std::size_t deltaBodyIndex,
            const Vector<Relation, allocator> &deltas,
            SourceOverride sourceOverride) const {
    Vector<uint32_t, allocator> order{m_alloc};
    Vector<uint8_t, allocator> used(rule.body.size(), uint8_t{0}, m_alloc);
    SmallVector<Variable, detail::MAX_BODY, allocator> bound{m_alloc};
    order.reserve(rule.body.size());

    while (order.size() < rule.body.size()) {
      std::size_t best = 0;
      std::size_t bestBound = 0;
      std::size_t bestSize = std::size_t(-1);
      bool found = false;
      for (std::size_t index = 0; index < rule.body.size(); ++index) {
        if (used[index] != 0) {
          continue;
        }
        const AtomInfo &atom = rule.body[index];
        SmallVector<Variable, detail::MAX_BODY, allocator> locallyBound{bound};
        std::size_t boundCount = 0;
        for (const Term term : atom.arguments) {
          if (term.isConstant()) {
            ++boundCount;
            continue;
          }
          const Variable variable = term.variable();
          if (std::ranges::find(locallyBound, variable) != locallyBound.end()) {
            ++boundCount;
          } else {
            locallyBound.push_back(variable);
          }
        }
        const uint32_t predicateId =
            static_cast<uint32_t>(detail::get_id(atom.predicate));
        std::size_t sourceSize = 0;
        if (index == sourceOverride.bodyIndex) {
          sourceSize = sourceOverride.relation->size();
        } else if (index == deltaBodyIndex) {
          sourceSize =
              m_predicateInfos[predicateId].kind == PredicateKind::partialOrder
                  ? m_partialOrderClosures[predicateId].deltaPairCount
                  : deltas[predicateId].size();
        } else if (m_predicateInfos[predicateId].kind ==
                   PredicateKind::partialOrder) {
          const PartialOrderClosure &closure =
              m_partialOrderClosures[predicateId];
          sourceSize = boundCount == 0   ? closure.reachablePairCount
                       : boundCount == 1 ? closure.nodes.size()
                                         : 1;
        } else {
          sourceSize =
              evaluation_relation(m_predicateInfos[predicateId]).size();
        }
        if (!found || boundCount > bestBound ||
            (boundCount == bestBound && sourceSize < bestSize)) {
          found = true;
          best = index;
          bestBound = boundCount;
          bestSize = sourceSize;
        }
      }
      assert(found);
      used[best] = 1;
      order.push_back(static_cast<uint32_t>(best));
      for (const Term term : rule.body[best].arguments) {
        if (term.isVariable() &&
            std::ranges::find(bound, term.variable()) == bound.end()) {
          bound.push_back(term.variable());
        }
      }
    }
    return order;
  }

  void join_rule(const RuleInfo &rule, span<const uint32_t> order,
                 std::size_t position, std::size_t deltaBodyIndex,
                 const Vector<Relation, allocator> &deltas, Binding &binding,
                 Relation &output, Relation *seedOutput,
                 SourceOverride sourceOverride,
                 Vector<Constant, allocator> &tupleScratch) {
    if (position == order.size()) {
      for (const AtomInfo &negative : rule.negativeBody) {
        tupleScratch.clear();
        for (const Term term : negative.arguments) {
          const Term resolved = resolve(term, binding);
          assert(resolved.isConstant());
          tupleScratch.push_back(resolved.constant());
        }
        PredicateInfo &predicate =
            m_predicateInfos[detail::get_id(negative.predicate)];
        if (is_virtual_interval(predicate)) {
          assert(tupleScratch.size() == 2);
          if (interval_intersects_contains(predicate, tupleScratch[0],
                                           tupleScratch[1])) {
            return;
          }
          continue;
        }
        if (predicate.kind == PredicateKind::partialOrder) {
          assert(tupleScratch.size() == 2);
          if (partial_order_contains(
                  static_cast<uint32_t>(detail::get_id(negative.predicate)),
                  tupleScratch[0], tupleScratch[1])) {
            return;
          }
          continue;
        }
        assert(relation_ready(predicate));
        if (contains_tuple(evaluation_relation(predicate), tupleScratch)) {
          return;
        }
      }

      tupleScratch.clear();
      for (const Term term : rule.head.arguments) {
        const Term resolved = resolve(term, binding);
        assert(resolved.isConstant());
        tupleScratch.push_back(resolved.constant());
      }
      const uint32_t headId =
          static_cast<uint32_t>(detail::get_id(rule.head.predicate));
      const PredicateInfo &head = m_predicateInfos[headId];
      if (head.kind == PredicateKind::partialOrder) {
        assert(tupleScratch.size() == 2);
        queue_partial_order_edge(headId, tupleScratch[0], tupleScratch[1]);
        return;
      }
      if (seedOutput != nullptr) {
        (void)insert_tuple(*seedOutput, tupleScratch);
      }
      if (!contains_tuple(head.materialized, tupleScratch)) {
        (void)insert_tuple(output, tupleScratch);
      }
      return;
    }

    const std::size_t bodyIndex = order[position];
    const AtomInfo &atom = rule.body[bodyIndex];
    const uint32_t predicateId =
        static_cast<uint32_t>(detail::get_id(atom.predicate));
    if (bodyIndex != sourceOverride.bodyIndex &&
        m_predicateInfos[predicateId].kind == PredicateKind::partialOrder) {
      visit_partial_order(
          predicateId, atom, binding,
          [&](span<const Constant> tuple) {
            const std::size_t bindingSize = binding.bindings.size();
            if (unify_tuple(atom.arguments, tuple, binding)) {
              join_rule(rule, order, position + 1, deltaBodyIndex, deltas,
                        binding, output, seedOutput, sourceOverride,
                        tupleScratch);
            }
            truncate_binding(binding, bindingSize);
          },
          bodyIndex == deltaBodyIndex);
      return;
    }
    const Relation &source =
        bodyIndex == sourceOverride.bodyIndex ? *sourceOverride.relation
        : bodyIndex == deltaBodyIndex
            ? deltas[predicateId]
            : evaluation_relation(m_predicateInfos[predicateId]);
    const RelationSelection selection = select_tuples(source, atom, binding);
    const auto visit = [&](span<const Constant> tuple) {
      const std::size_t bindingSize = binding.bindings.size();
      if (unify_tuple(atom.arguments, tuple, binding)) {
        join_rule(rule, order, position + 1, deltaBodyIndex, deltas, binding,
                  output, seedOutput, sourceOverride, tupleScratch);
      }
      truncate_binding(binding, bindingSize);
    };

    if (!selection.indexed) {
      for (uint32_t index = 0; index < source.size(); ++index) {
        visit(source.tuple(index));
      }
    } else if (selection.indices != nullptr) {
      for (const uint32_t index : *selection.indices) {
        visit(source.tuple(index));
      }
    } else if (selection.exactTuple != noTuple) {
      for (uint32_t index = selection.exactTuple; index != noTuple;
           index = source.tupleCollisionNext[index]) {
        visit(source.tuple(index));
      }
    }
  }

private: // Unification and relation storage
  [[nodiscard]] uint32_t predicate_stratum(Predicate predicate) const noexcept {
    return m_predicateInfos[detail::get_id(predicate)].stratum;
  }
  [[nodiscard]] static uint64_t mix_hash(uint64_t value) noexcept {
    value ^= value >> 30;
    value *= uint64_t{0xbf58476d1ce4e5b9};
    value ^= value >> 27;
    value *= uint64_t{0x94d049bb133111eb};
    return value ^ (value >> 31);
  }

  [[nodiscard]] static uint64_t combine_hash(uint64_t lhs,
                                             uint64_t rhs) noexcept {
    return mix_hash(
        lhs ^ (rhs + uint64_t{0x9e3779b97f4a7c15} + (lhs << 6) + (lhs >> 2)));
  }

  [[nodiscard]] static uint64_t
  tuple_hash(span<const Constant> arguments) noexcept {
    uint64_t hash = mix_hash(arguments.size());
    for (const Constant argument : arguments) {
      hash = combine_hash(hash, mix_hash(detail::get_id(argument)));
    }
    return hash;
  }

  [[nodiscard]] static uint64_t argument_hash(std::size_t position,
                                              Constant argument) noexcept {
    return combine_hash(mix_hash(position), mix_hash(detail::get_id(argument)));
  }

  void index_tuple(Relation &relation, uint32_t index) {
    auto [bucket, inserted] = relation.tupleIndex.try_emplace(
        tuple_hash(relation.tuple(index)), index);
    relation.tupleCollisionNext.push_back(inserted ? noTuple
                                                   : (*bucket).second);
    if (!inserted) {
      (*bucket).second = index;
    }
  }

  [[nodiscard]] bool insert_tuple(Relation &relation,
                                  span<const Constant> arguments) {
    if (relation.tupleIndexed) {
      const auto tupleBucket = relation.tupleIndex.find(tuple_hash(arguments));
      if (tupleBucket != relation.tupleIndex.end()) {
        for (uint32_t index = (*tupleBucket).second; index != noTuple;
             index = relation.tupleCollisionNext[index]) {
          if (std::ranges::equal(relation.tuple(index), arguments)) {
            return false;
          }
        }
      }
    } else {
      for (uint32_t index = 0; index < relation.size(); ++index) {
        if (std::ranges::equal(relation.tuple(index), arguments)) {
          return false;
        }
      }
    }

    assert(arguments.size() == relation.arity);
    const uint32_t index = relation.tupleCount++;
    for (const Constant argument : arguments) {
      relation.arguments.push_back(argument);
    }

    if (relation.tupleIndexed) {
      index_tuple(relation, index);
    } else if (relation.size() >= 8) {
      relation.tupleIndexed = true;
      relation.tupleIndex.reserve(relation.size());
      relation.tupleCollisionNext.reserve(relation.size());
      for (uint32_t existing = 0; existing < relation.size(); ++existing) {
        index_tuple(relation, existing);
      }
    }

    if (relation.indexArguments) {
      for (std::size_t position = 0; position < arguments.size(); ++position) {
        const uint64_t argumentKey =
            argument_hash(position, arguments[position]);
        auto [bucket, inserted] = relation.argumentIndex.try_emplace(
            argumentKey, TupleIndices{m_alloc});
        (void)inserted;
        (*bucket).second.push_back(index);
      }
    }
    return true;
  }

  void clear_relation(Relation &relation) {
    const bool indexArguments = relation.indexArguments;
    const uint32_t arity = relation.arity;
    relation = Relation{m_alloc, indexArguments, arity};
  }

  [[nodiscard]] RelationSelection select_tuples(const Relation &relation,
                                                const AtomInfo &atom,
                                                const Binding &binding) const {
    bool ground = true;
    uint64_t tupleHash = mix_hash(atom.arguments.size());
    const TupleIndices *smallest = nullptr;
    bool indexed = false;

    for (std::size_t position = 0; position < atom.arguments.size();
         ++position) {
      const Term resolved = resolve(atom.arguments[position], binding);
      if (resolved.isVariable()) {
        ground = false;
        continue;
      }

      indexed = true;
      const Constant constant = resolved.constant();
      tupleHash = combine_hash(tupleHash, mix_hash(detail::get_id(constant)));
      const auto it =
          relation.argumentIndex.find(argument_hash(position, constant));
      if (it == relation.argumentIndex.end()) {
        return RelationSelection{.indexed = true, .indices = nullptr};
      }
      const TupleIndices &indices = (*it).second;
      if (smallest == nullptr || indices.size() < smallest->size()) {
        smallest = &indices;
      }
    }

    if (ground && relation.tupleIndexed) {
      const auto it = relation.tupleIndex.find(tupleHash);
      return RelationSelection{
          .indexed = true,
          .indices = nullptr,
          .exactTuple =
              it == relation.tupleIndex.end() ? noTuple : (*it).second,
      };
    }
    return RelationSelection{.indexed = indexed, .indices = smallest};
  }

  [[nodiscard]] bool contains_tuple(const Relation &relation,
                                    span<const Constant> arguments) const {
    if (!relation.tupleIndexed) {
      for (uint32_t index = 0; index < relation.size(); ++index) {
        if (std::ranges::equal(relation.tuple(index), arguments)) {
          return true;
        }
      }
      return false;
    }
    const auto it = relation.tupleIndex.find(tuple_hash(arguments));
    if (it == relation.tupleIndex.end()) {
      return false;
    }
    for (uint32_t index = (*it).second; index != noTuple;
         index = relation.tupleCollisionNext[index]) {
      if (std::ranges::equal(relation.tuple(index), arguments)) {
        return true;
      }
    }
    return false;
  }

  [[nodiscard]] Term resolve(Term term, const Binding &binding) const {
    if (term.isVariable()) {
      for (const auto &[variable, constant] : binding.bindings) {
        if (variable == term.variable()) {
          return Term{constant};
        }
      }
    }
    return term;
  }

  [[nodiscard]] bool unify_tuple(span<const Term> terms,
                                 span<const Constant> tuple,
                                 Binding &binding) const {
    assert(terms.size() == tuple.size());
    const std::size_t initialSize = binding.bindings.size();
    for (std::size_t index = 0; index < terms.size(); ++index) {
      const Term resolved = resolve(terms[index], binding);
      if (resolved.isConstant()) {
        if (resolved.constant() != tuple[index]) {
          truncate_binding(binding, initialSize);
          return false;
        }
      } else {
        binding.bindings.emplace_back(resolved.variable(), tuple[index]);
      }
    }
    return true;
  }

  void truncate_binding(Binding &binding, std::size_t size) const {
    while (binding.bindings.size() > size) {
      binding.bindings.pop_back();
    }
  }

private: // Cache management
  void clear_virtual_selections() {
    for (PredicateInfo &predicate : m_predicateInfos) {
      if (!predicate.virtualSelectionValid) {
        continue;
      }
      predicate.virtualSelection = BitVector<uint64_t, allocator>{0, m_alloc};
      predicate.virtualSelectionValid = false;
    }
  }

  [[nodiscard]] Variable make_variable() noexcept {
    return detail::make_variable(m_nextVariable++);
  }

  [[nodiscard]] static std::size_t answer_usage(std::size_t arity) noexcept {
    constexpr std::size_t estimatedIndexOverhead = 32;
    return arity * sizeof(Constant) + estimatedIndexOverhead;
  }

  [[nodiscard]] static std::size_t
  materialization_usage(const PredicateInfo &predicate) noexcept {
    if (!predicate.materializedValid) {
      return 0;
    }
    return sizeof(Predicate) + sizeof(Relation) + predicate.specializedUsage +
           predicate.materialized.size() * answer_usage(predicate.arity);
  }

  [[nodiscard]] static std::size_t
  partial_order_usage(const PartialOrderClosure &closure) noexcept {
    std::size_t usage =
        closure.nodes.size() *
            (sizeof(Constant) + 3 * sizeof(BitVector<uint64_t, allocator>)) +
        closure.nodeLookup.size() * sizeof(uint32_t);
    const auto addRows = [&](const auto &rows) noexcept {
      for (const BitVector<uint64_t, allocator> &row : rows) {
        usage += row.word_count() * sizeof(uint64_t);
      }
    };
    addRows(closure.generators);
    addRows(closure.reachable);
    addRows(closure.predecessors);
    return usage;
  }

  void recompute_cache_usage() noexcept {
    m_tableCacheUsage = 0;
    for (const PredicateInfo &predicate : m_predicateInfos) {
      m_tableCacheUsage += materialization_usage(predicate);
    }
  }

  void invalidate_materializations() {
    for (std::size_t id = 0; id < m_predicateInfos.size(); ++id) {
      PredicateInfo &predicate = m_predicateInfos[id];
      if (predicate.materializedValid) {
        clear_relation(predicate.materialized);
        if (predicate.kind == PredicateKind::partialOrder) {
          m_partialOrderClosures[id] = PartialOrderClosure{m_alloc};
        }
        predicate.specializedUsage = 0;
        predicate.materializedValid = false;
      }
      if (predicate.virtualSelectionValid) {
        predicate.virtualSelection = BitVector<uint64_t, allocator>{0, m_alloc};
        predicate.virtualSelectionValid = false;
      }
    }
    m_tableCacheUsage = 0;
  }

  void enforce_table_cache_limit() {
    if (m_evaluating) {
      return;
    }
    while (m_tableCacheUsage > m_tableCacheLimit) {
      PredicateInfo *oldest = nullptr;
      for (PredicateInfo &predicate : m_predicateInfos) {
        if (predicate.materializedValid &&
            (oldest == nullptr || predicate.lastAccess < oldest->lastAccess)) {
          oldest = &predicate;
        }
      }
      if (oldest == nullptr) {
        break;
      }
      m_tableCacheUsage -= materialization_usage(*oldest);
      clear_relation(oldest->materialized);
      if (oldest->kind == PredicateKind::partialOrder) {
        const std::size_t id =
            static_cast<std::size_t>(oldest - m_predicateInfos.data());
        m_partialOrderClosures[id] = PartialOrderClosure{m_alloc};
      }
      oldest->specializedUsage = 0;
      oldest->materializedValid = false;
    }
  }

  [[nodiscard]] bool recompute_strata() noexcept {
    for (PredicateInfo &predicate : m_predicateInfos) {
      predicate.stratum = 0;
      predicate.dependsOnNegation = false;
    }

    const uint32_t predicateCount =
        static_cast<uint32_t>(m_predicateInfos.size());
    for (uint32_t pass = 0; pass <= predicateCount; ++pass) {
      bool changed = false;
      for (const RuleInfo &rule : m_rules) {
        uint32_t required = 0;
        for (const AtomInfo &atom : rule.body) {
          required = std::max(required, predicate_stratum(atom.predicate));
        }
        for (const AtomInfo &atom : rule.negativeBody) {
          const uint32_t bodyStratum = predicate_stratum(atom.predicate);
          if (bodyStratum == predicateCount) {
            return false;
          }
          required = std::max(required, bodyStratum + 1);
        }

        PredicateInfo &head =
            m_predicateInfos[detail::get_id(rule.head.predicate)];
        if (head.stratum < required) {
          head.stratum = required;
          changed = true;
        }
      }
      for (PredicateInfo &predicate : m_predicateInfos) {
        if (predicate.kind != PredicateKind::cover &&
            predicate.kind != PredicateKind::uniqueCover &&
            predicate.kind != PredicateKind::intervalIntersects) {
          continue;
        }
        uint32_t sourceStratum =
            m_predicateInfos[predicate.primarySource].stratum;
        if (predicate.kind == PredicateKind::uniqueCover ||
            predicate.kind == PredicateKind::intervalIntersects) {
          sourceStratum =
              std::max(sourceStratum,
                       m_predicateInfos[predicate.secondarySource].stratum);
        }
        if (sourceStratum == predicateCount) {
          return false;
        }
        if (predicate.stratum < sourceStratum + 1) {
          predicate.stratum = sourceStratum + 1;
          changed = true;
        }
      }
      if (!changed) {
        break;
      }
      if (pass == predicateCount) {
        return false;
      }
    }

    bool changed = true;
    while (changed) {
      changed = false;
      for (const RuleInfo &rule : m_rules) {
        bool dependsOnNegation = !rule.negativeBody.empty();
        for (const AtomInfo &atom : rule.body) {
          dependsOnNegation |= m_predicateInfos[detail::get_id(atom.predicate)]
                                   .dependsOnNegation;
        }
        for (const AtomInfo &atom : rule.negativeBody) {
          dependsOnNegation |= m_predicateInfos[detail::get_id(atom.predicate)]
                                   .dependsOnNegation;
        }

        PredicateInfo &head =
            m_predicateInfos[detail::get_id(rule.head.predicate)];
        if (dependsOnNegation && !head.dependsOnNegation) {
          head.dependsOnNegation = true;
          changed = true;
        }
      }
      for (PredicateInfo &predicate : m_predicateInfos) {
        if (predicate.kind != PredicateKind::cover &&
            predicate.kind != PredicateKind::uniqueCover &&
            predicate.kind != PredicateKind::intervalIntersects) {
          continue;
        }
        bool dependsOnNegation = predicate.kind == PredicateKind::cover ||
                                 predicate.kind == PredicateKind::uniqueCover;
        dependsOnNegation |=
            m_predicateInfos[predicate.primarySource].dependsOnNegation;
        if (predicate.kind == PredicateKind::uniqueCover ||
            predicate.kind == PredicateKind::intervalIntersects) {
          dependsOnNegation |=
              m_predicateInfos[predicate.secondarySource].dependsOnNegation;
        }
        if (dependsOnNegation && !predicate.dependsOnNegation) {
          predicate.dependsOnNegation = true;
          changed = true;
        }
      }
    }
    return true;
  }

private: // Validation
  [[nodiscard]] bool isValid(Predicate predicate) const noexcept {
    return detail::get_id(predicate) < m_predicateInfos.size();
  }

  [[nodiscard]] bool isValid(Atom atom) const noexcept {
    return isValid(atom.predicate) &&
           m_predicateInfos[detail::get_id(atom.predicate)].arity ==
               atom.arguments.size();
  }

  [[nodiscard]] bool isValid(Fact fact) const noexcept {
    return isValid(fact.predicate) &&
           m_predicateInfos[detail::get_id(fact.predicate)].arity ==
               fact.arguments.size();
  }

  [[nodiscard]] bool isValid(Rule rule) const noexcept {
    const bool atomsValid =
        isValid(rule.head) &&
        std::ranges::all_of(
            rule.body,
            [this](const Atom &atom) noexcept { return isValid(atom); }) &&
        std::ranges::all_of(
            rule.negativeBody,
            [this](const Atom &atom) noexcept { return isValid(atom); });
    if (!atomsValid) {
      return false;
    }

    const auto occursInPositiveBody = [&](Variable variable) noexcept {
      return std::ranges::any_of(rule.body, [&](const Atom &atom) noexcept {
        return std::ranges::any_of(
            atom.arguments, [&](const Term &argument) noexcept {
              return argument.isVariable() && argument.variable() == variable;
            });
      });
    };

    for (const Term term : rule.head.arguments) {
      if (term.isVariable() && !occursInPositiveBody(term.variable())) {
        return false;
      }
    }
    for (const Atom &atom : rule.negativeBody) {
      for (const Term term : atom.arguments) {
        if (term.isVariable() && !occursInPositiveBody(term.variable())) {
          return false;
        }
      }
    }
    return true;
  }

private:
  uint64_t m_nextConstant = 0;
  uint64_t m_nextVariable = 0;
  uint64_t m_cacheClock = 0;
  uint64_t m_programVersion = 0;
  uint64_t m_optimizedVersion = 0;
  uint32_t m_failedPlan = std::numeric_limits<uint32_t>::max();
  bool m_evaluating = false;
  [[no_unique_address]] allocator m_alloc;
  Vector<PredicateInfo, allocator> m_predicateInfos;
  Vector<RuleInfo, allocator> m_rules;
  Vector<PartialOrderClosure, allocator> m_partialOrderClosures;
  std::size_t m_tableCacheLimit;
  std::size_t m_tableCacheUsage = 0;
};

} // namespace strobe::logic
