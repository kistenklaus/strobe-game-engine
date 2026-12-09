#include "strobe/flowlog/repr/op_model.hpp"
#include "strobe/core/graph/algorithms/topological_sort.hpp"
#include "strobe/core/graph/graph_builder.hpp"
#include "strobe/flowlog/repr/logical_model.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#include <limits>
#include <tuple>
#include <utility>

namespace strobe::flowlog::repr::compiler {

namespace {

template <typename Edge>
void reduce_operation_edges(const Graph<> &closure,
                            GraphBuilder<OpNode, Edge> &reduced) {
  const auto order = graph::topological_sort(closure);
  Vector<size_t> rank(closure.nodeCount());
  for (size_t i = 0; i < order.size(); ++i) {
    rank[*order[i]] = i;
  }

  Vector<NodeId> targets;
  Vector<NodeId> covered_from(closure.nodeCount());
  for (NodeId source : order) {
    targets.clear();
    for (EdgeId edge : closure.outgoing(source)) {
      targets.push_back(closure.dst(edge));
    }
    std::ranges::sort(targets, {},
                      [&](NodeId target) { return rank[*target]; });
    for (NodeId target : targets) {
      if (covered_from[*target] == source) {
        continue;
      }
      reduced.addEdge(source, target, Edge{});
      // The relation gives every operation reachable through this target.
      for (EdgeId edge : closure.outgoing(target)) {
        covered_from[*closure.dst(edge)] = source;
      }
    }
  }
}

struct LoopCarriedDependency {
  NodeId source;
  NodeId target;
  intr::MemoryLocation *location;
};

Vector<bool> find_boundary_discards(const Graph<OpNode, CarriedLocations> &ops,
                                    size_t location_count) {
  struct AccessBounds {
    size_t first = std::numeric_limits<size_t>::max();
    size_t last = 0;
  };

  Vector<AccessBounds> bounds(location_count);
  for (size_t i = 0; i < ops.nodeCount(); ++i) {
    const OpNode &node = ops.get(NodeId{i});
    if (node.lazy) {
      continue;
    }
    // Operation indices follow recording order.
    const size_t order = node.operation->index;
    for (const auto *loc : node.accesses) {
      auto &access = bounds[loc->index];
      access.first = std::min(access.first, order);
      access.last = std::max(access.last, order);
    }
  }

  Vector<bool> discarded(location_count, false);
  for (size_t i = 0; i < ops.nodeCount(); ++i) {
    const auto *op = ops.get(NodeId{i}).operation;
    if (const auto *loc = op->discards) {
      const auto &access = bounds[loc->index];
      if (op->index < access.first || op->index > access.last) {
        discarded[loc->index] = true;
      }
    }
  }
  return discarded;
}

} // namespace

OpModel build_op_model(intr::LogicalModel *logic) {
  using intr::Operation;
  using meta::Any;
  meta::Model &model = logic->model;
  const auto operations = model.all_of<Operation>();
  Vector<OpNode> nodes(operations.size());
  for (Operation *op : operations) {
    nodes[op->index].operation = op;
  }

  intr::Block *once_block = nullptr;
  intr::Block *shutdown_block = nullptr;
  model.given([&](Any<intr::Block> block) {
    for (const auto &match : *logic->block_once(block)) {
      once_block = match[block];
    }
    for (const auto &match : *logic->block_shutdown(block)) {
      shutdown_block = match[block];
    }
  });
  model.given([&](Any<Operation> op, Any<intr::Block> block) {
    for (const auto &match : *logic->op_block(op, block)) {
      nodes[match[op]->index].block = match[block];
    }
  });
  model.given([&](Any<Operation> op, Any<intr::MemoryLocation> loc) {
    for (const auto &match : *logic->op_accesses(op, loc)) {
      nodes[match[op]->index].accesses.push_back(match[loc]);
    }
  });

  enum Phase { Init, Submit, Shutdown };
  struct Placement {
    Phase phase;
    NodeId node;
  };
  Vector<Placement> placements(operations.size());
  std::array<GraphBuilder<>, 3> closures;
  GraphBuilder<OpNode> init;
  GraphBuilder<OpNode, CarriedLocations> submit;
  GraphBuilder<OpNode> shutdown;
  for (size_t i = 0; i < nodes.size(); ++i) {
    auto &node = nodes[i];
    auto &placement = placements[i];
    if (node.block == once_block) {
      placement = {Init, init.addNode(std::move(node))};
    } else if (node.block == shutdown_block) {
      placement = {Shutdown, shutdown.addNode(std::move(node))};
    } else {
      node.lazy = *logic->op_lazy(node.operation);
      placement = {Submit, submit.addNode(std::move(node))};
    }
    closures[placement.phase].addNode();
  }

  model.given([&](Any<Operation> a, Any<Operation> b) {
    for (const auto &match : *logic->op_happens_before(a, b)) {
      const auto &source = placements[match[a]->index];
      const auto &target = placements[match[b]->index];
      assert(source.phase <= target.phase);
      if (source.phase == target.phase) {
        closures[source.phase].addEdge(source.node, target.node);
      }
    }
  });

  reduce_operation_edges(closures[Init].finish(), init);
  reduce_operation_edges(closures[Shutdown].finish(), shutdown);
  reduce_operation_edges(closures[Submit].finish(), submit);

  Vector<LoopCarriedDependency> loop_edges;
  model.given([&](Any<Operation> a, Any<Operation> b,
                  Any<intr::MemoryLocation> loc) {
    for (const auto &match : *logic->loop_carried(a, b, loc)) {
      const auto &source = placements[match[a]->index];
      const auto &target = placements[match[b]->index];
      assert(source.phase == Submit && target.phase == Submit);
      loop_edges.emplace_back(source.node, target.node, match[loc]);
    }
  });
  std::ranges::sort(loop_edges, {}, [](const LoopCarriedDependency &edge) {
    return std::tuple{edge.source, edge.target, edge.location->index};
  });
  // Keep the carried locations even when another path supplies the ordering.
  for (size_t i = 0; i < loop_edges.size();) {
    const NodeId source = loop_edges[i].source;
    const NodeId target = loop_edges[i].target;
    CarriedLocations carried;
    do {
      carried.push_back(loop_edges[i].location);
      ++i;
    } while (i < loop_edges.size() && loop_edges[i].source == source &&
             loop_edges[i].target == target);
    submit.addEdge(source, target, std::move(carried));
  }

  Vector<intr::MemoryLocation *> locations{
      model.all_of<intr::MemoryLocation>()};
  std::ranges::sort(locations, {}, &intr::MemoryLocation::index);
  for (intr::MemoryLocation *loc : locations) {
    loc->storage = *logic->loc_static(loc) ? intr::Storage::Static
                                           : intr::Storage::Automatic;
  }
  auto submit_graph = submit.finish();
  auto discarded = find_boundary_discards(submit_graph, locations.size());
  Vector<DiscardedConflict> discarded_conflicts;
  model.given([&](Any<Operation> a, Any<Operation> b,
                  Any<intr::MemoryLocation> loc) {
    for (const auto &match : *logic->discarded_conflict(a, b, loc)) {
      const auto &source = placements[match[a]->index];
      const auto &target = placements[match[b]->index];
      assert(source.phase == Submit && target.phase == Submit);
      discarded_conflicts.emplace_back(source.node, target.node, match[loc]);
    }
  });
  return OpModel{
      .submit = std::move(submit_graph),
      .init = init.finish(),
      .shutdown = shutdown.finish(),
      .locations = std::move(locations),
      .discarded_at_boundary = std::move(discarded),
      .discarded_conflicts = std::move(discarded_conflicts),
  };
}

} // namespace strobe::flowlog::repr::compiler
