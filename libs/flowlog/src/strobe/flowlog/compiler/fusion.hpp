#pragma once

#include "strobe/core/graph/algorithms/topological_sort.hpp"
#include "strobe/core/graph/graph_builder.hpp"
#include "strobe/flowlog/compiler/tir.hpp"
#include <algorithm>
#include <cstddef>
#include <tuple>
#include <utility>

namespace strobe::flowlog::compiler {
namespace detail {

inline Graph<>
same_submit_graph(const Graph<LIR::Segment, LIR::Dependency> &submit) {
  GraphBuilder<> builder;
  for (std::size_t i = 0; i < submit.nodeCount(); ++i) {
    builder.addNode();
  }
  for (std::size_t i = 0; i < submit.edgeCount(); ++i) {
    const EdgeId edge{i};
    if (submit.get(edge).kind() == LIR::DependencyKind::SameSubmit) {
      builder.addEdge(submit.src(edge), submit.dst(edge));
    }
  }
  return builder.finish();
}

inline Graph<> reduce_same_submit(const Graph<> &graph,
                                  span<const NodeId> order) {
  GraphBuilder<> reduced;
  Vector<std::size_t> rank(graph.nodeCount());
  for (std::size_t i = 0; i < order.size(); ++i) {
    rank[*order[i]] = i;
    reduced.addNode();
  }

  Vector<NodeId> targets;
  Vector<NodeId> covered_from(graph.nodeCount());
  Vector<NodeId> pending;
  for (const auto source : order) {
    targets.clear();
    for (const auto edge : graph.outgoing(source)) {
      targets.push_back(graph.dst(edge));
    }
    std::ranges::sort(targets, {},
                      [&](NodeId target) { return rank[*target]; });
    for (const auto target : targets) {
      if (covered_from[*target] == source) {
        continue;
      }
      reduced.addEdge(source, target);
      if (target == targets.back()) {
        break;
      }

      // Later direct successors reachable through this target are redundant.
      covered_from[*target] = source;
      pending.push_back(target);
      while (!pending.empty()) {
        const auto node = pending.back();
        pending.pop_back();
        for (const auto edge : graph.outgoing(node)) {
          const auto next = graph.dst(edge);
          if (covered_from[*next] != source &&
              rank[*next] <= rank[*targets.back()]) {
            covered_from[*next] = source;
            pending.push_back(next);
          }
        }
      }
    }
  }
  return reduced.finish();
}

struct FusedDependency {
  NodeId source;
  NodeId target;
  LIR::Dependency dependency;

  auto key() const noexcept {
    const auto &carried = dependency.carried;
    return std::tuple{source, target, dependency.kind(),
                      carried ? carried->location->index() : 0u,
                      carried ? carried->kind : DIR::DependencyKind::Ordering};
  }
};

inline Graph<TIR::Task, LIR::Dependency>
fuse_submit(const Graph<LIR::Segment, LIR::Dependency> &submit) {
  const auto same_submit = same_submit_graph(submit);
  const auto order = graph::topological_sort(same_submit);
  const auto reduced = reduce_same_submit(same_submit, order);

  GraphBuilder<TIR::Task, LIR::Dependency> builder;
  Vector<NodeId> tasks(submit.nodeCount());
  for (const auto segment : order) {
    auto &task = tasks[*segment];
    if (!task) {
      task = builder.addNode();
    }
    builder.get(task).operations.append(submit.get(segment).operations);

    const auto outgoing = reduced.outgoing(segment);
    if (outgoing.size() == 1) {
      const auto successor = reduced.dst(outgoing.front());
      if (reduced.indeg(successor) == 1) {
        tasks[*successor] = task;
      }
    }
  }

  Vector<FusedDependency> edges;
  for (std::size_t i = 0; i < reduced.edgeCount(); ++i) {
    const EdgeId edge{i};
    const auto source = tasks[*reduced.src(edge)];
    const auto target = tasks[*reduced.dst(edge)];
    if (source != target) {
      edges.push_back(FusedDependency{source, target, {}});
    }
  }
  for (std::size_t i = 0; i < submit.edgeCount(); ++i) {
    const EdgeId edge{i};
    const auto &dependency = submit.get(edge);
    if (dependency.kind() == LIR::DependencyKind::InterSubmit) {
      edges.push_back(FusedDependency{tasks[*submit.src(edge)],
                                      tasks[*submit.dst(edge)], dependency});
    }
  }

  std::ranges::sort(edges, {}, &FusedDependency::key);
  const auto duplicates = std::ranges::unique(edges, {}, &FusedDependency::key);
  for (auto it = edges.begin(); it != duplicates.begin(); ++it) {
    builder.addEdge(it->source, it->target, it->dependency);
  }
  return builder.finish();
}

} // namespace detail

[[nodiscard]] inline TIR fusion(LIR lir) {
  ZoneScopedN("flowlog::fusion");
  return {
      .init = {std::move(lir.init)},
      .submit = detail::fuse_submit(lir.submit),
      .shutdown = {std::move(lir.shutdown)},
      .locations = std::move(lir.locations),
  };
}

} // namespace strobe::flowlog::compiler
