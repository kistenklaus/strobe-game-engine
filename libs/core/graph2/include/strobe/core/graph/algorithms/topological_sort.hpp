#pragma once

#include "strobe/core/containers/vector.hpp"
#include "strobe/core/graph/graph.hpp"
#include "strobe/core/memory/allocator_traits.hpp"
#include "strobe/core/memory/mallocator.hpp"

namespace strobe::graph {

template <typename V = std::monostate, typename E = std::monostate,
          typename W = std::monostate, Allocator GA = Mallocator, Allocator A = Mallocator>
Vector<NodeId, A> topological_sort(const Graph<V, E, W, A> &graph,
                                   const A &allocator = {}) {

  Vector<size_t, A> indeg{graph.nodeCount(), 0, allocator};
  Vector<NodeId, A> ready{allocator};
  Vector<NodeId, A> order{allocator};

  for (uint32_t node = 0; node < graph.nodeCount(); ++node) {
    indeg[node] = graph.incoming(NodeId{node}).size();
    if (indeg[node] == 0) {
      ready.push_back(NodeId{node});
    }
  }

  size_t head = 0;
  while (head < ready.size()) {
    const auto node = ready[head++];
    order.push_back(node);
    for (const EdgeId edge : graph.outgoing(node)) {
      const NodeId destination = graph.dst(edge);
      if (--indeg[*destination] == 0) {
        ready.push_back(destination);
      }
    }
  }
  assert(order.size() == graph.nodeCount());
  return order;
}

} // namespace strobe::graph
