#pragma once

#include "strobe/core/graph/detail/graph_storage.hpp"
#include "strobe/core/graph/edge_id.hpp"
#include "strobe/core/graph/node_id.hpp"
#include "strobe/core/memory/allocator_traits.hpp"
#include "strobe/core/memory/mallocator.hpp"
#include <type_traits>
#include <variant>

namespace strobe {

template <typename V = std::monostate, typename E = std::monostate,
          typename W = std::monostate, Allocator A = Mallocator>
class Graph {
public:
  using allocator = std::remove_cvref_t<A>;
  using allocator_traits = AllocatorTraits<allocator>;

  explicit Graph(
      const graph::detail::GraphStorage<V, E, W, A> &storage) noexcept
      : m_storage(storage) {}

  [[nodiscard]] const V &get(NodeId nid) const noexcept {
    return m_storage.nodes()[*nid].value;
  }

  [[nodiscard]] const E &get(EdgeId eid) const noexcept {
    return m_storage.edges()[*eid].value;
  }

  [[nodiscard]] span<const EdgeId> incoming(NodeId nid) const noexcept {
    auto &node = m_storage.nodes()[*nid];
    return m_storage.incoming().subspan(node.incoming, node.indeg);
  }

  [[nodiscard]] span<const EdgeId> outgoing(NodeId nid) const noexcept {
    auto &node = m_storage.nodes()[*nid];
    return m_storage.outgoing().subspan(node.outgoing, node.outdeg);
  }

  [[nodiscard]] uint32_t indeg(NodeId nid) const noexcept {
    return m_storage.nodes()[*nid].indeg;
  }
  [[nodiscard]] uint32_t outdeg(NodeId nid) const noexcept {
    return m_storage.nodes()[*nid].outdeg;
  }

  [[nodiscard]] const W &weight(EdgeId eid) const noexcept {
    return m_storage.edges()[*eid].weight;
  }

  [[nodiscard]] NodeId src(EdgeId eid) const noexcept {
    return NodeId{m_storage.edges()[*eid].src};
  }

  [[nodiscard]] NodeId dst(EdgeId eid) const noexcept {
    return NodeId{m_storage.edges()[*eid].dst};
  }

  [[nodiscard]] uint32_t nodeCount() const noexcept {
    return m_storage.header().nodeCount;
  }

  [[nodiscard]] uint32_t edgeCount() const noexcept {
    return m_storage.header().edgeCount;
  }

private:
  graph::detail::GraphStorage<V, E, W, A> m_storage;
};

} // namespace strobe
