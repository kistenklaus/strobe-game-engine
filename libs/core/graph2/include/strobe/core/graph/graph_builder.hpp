#pragma once

#include "edge_id.hpp"
#include "node_id.hpp"
#include "strobe/core/containers/span.hpp"
#include "strobe/core/containers/vector.hpp"
#include "strobe/core/graph/detail/graph_storage.hpp"
#include "strobe/core/graph/graph.hpp"
#include "strobe/core/memory/allocator_traits.hpp"
#include "strobe/core/memory/mallocator.hpp"
#include <concepts>
#include <fmt/base.h>
#include <memory>
#include <type_traits>
namespace strobe {

template <typename V = std::monostate, typename E = std::monostate,
          typename W = std::monostate, Allocator A = Mallocator>
class GraphBuilder {
public:
  using allocator = std::remove_cvref_t<A>;
  using allocator_traits = AllocatorTraits<allocator>;

  GraphBuilder(const allocator &alloc = {}) noexcept
      : m_nodes(alloc), m_edges(alloc) {}

  template <typename... Args>
    requires std::constructible_from<V, Args...>
  NodeId addNode(Args &&...args) noexcept(
      std::is_nothrow_constructible_v<V, Args...>) {
    NodeId nid{m_nodes.size()};
    m_nodes.emplace_back();
    std::construct_at(&m_nodes[*nid], std::forward<Args>(args)...);
    return nid;
  }

  template <typename U = E, typename U2 = W>
  EdgeId
  addEdge(NodeId src, NodeId dst, U value = {},
          U2 weight = {}) noexcept(std::is_nothrow_constructible_v<E, U> &&
                                   std::is_nothrow_constructible_v<W, U2>) {
    EdgeId eid{m_edges.size()};
    m_edges.emplace_back();
    std::construct_at(&m_edges[*eid], Edge{
                                          .src = src,
                                          .dst = dst,
                                          .value = std::forward<U>(value),
                                          .weight = std::forward<U2>(weight),
                                      });
    return eid;
  }

  V &get(NodeId nid) noexcept { return m_nodes[*nid]; }

  const V &get(NodeId nid) const noexcept { return m_nodes[*nid]; }

  NodeId src(EdgeId eid) noexcept { return m_edges[*eid].src; }

  NodeId dst(EdgeId eid) noexcept { return m_edges[*eid].dst; }

  W &weight(EdgeId eid) noexcept { return m_edges[*eid].weight; }
  const W &weight(EdgeId eid) const noexcept { return m_edges[*eid].weight; }

  E &get(EdgeId eid) noexcept { return m_edges[*eid].value; }
  const E &get(EdgeId eid) const noexcept { return m_edges[*eid].value; }

  template <Allocator B = A>
  strobe::Graph<V, E, W, B> finish(const B &alloc = {}) {
    using allocator = std::remove_cvref_t<B>;
    using allocator_traits = AllocatorTraits<allocator>;

    using Layout = graph::detail::GraphStorageLayout<V, E, W, B>;
    using Storage = graph::detail::GraphStorage<V, E, W, B>;
    Layout layout = Layout::create(static_cast<uint32_t>(m_nodes.size()),
                                   static_cast<uint32_t>(m_edges.size()));

    allocator tmp_alloc = alloc;

    fmt::println("size : {}, alignment : {}", layout.allocationSize,
                 layout.allocationAlignment);

    void *memory = allocator_traits::allocate(tmp_alloc, layout.allocationSize,
                                              layout.allocationAlignment);

    typename Storage::Header *header =
        reinterpret_cast<typename Storage::Header *>(memory);
    std::construct_at(header, std::move(tmp_alloc));
    header->nodeCount = static_cast<uint32_t>(m_nodes.size());
    header->edgeCount = static_cast<uint32_t>(m_edges.size());
    header->size = layout.allocationSize;
    header->incomingOffset = layout.incomingOffet;

    Storage storage{memory};

    auto nodes = storage.nodes();
    assert(nodes.size() == m_nodes.size());

    for (uint32_t i = 0; i < nodes.size(); ++i) {
      std::construct_at(&nodes[i], typename Storage::Node{
                                       .indeg = 0,
                                       .incoming = 0,
                                       .outdeg = 0,
                                       .outgoing = 0,
                                       .value = std::move(m_nodes[i]),
                                   });
    }

    auto edges = storage.edges();
    assert(edges.size() == m_edges.size());

    for (uint32_t i = 0; i < edges.size(); ++i) {
      std::construct_at(&edges[i], typename Storage::Edge{
                                       .src = m_edges[i].src,
                                       .dst = m_edges[i].dst,
                                       .value = std::move(m_edges[i].value),
                                       .weight = std::move(m_edges[i].weight),
                                   });
      nodes[*m_edges[i].src].outdeg += 1;
      nodes[*m_edges[i].dst].indeg += 1;
    }

    uint32_t indeg_scan = 0;
    uint32_t outdeg_scan = 0;
    for (uint32_t i = 0; i < nodes.size(); ++i) {
      nodes[i].incoming = indeg_scan;
      indeg_scan += nodes[i].indeg;

      nodes[i].outgoing = outdeg_scan;
      outdeg_scan += nodes[i].outdeg;

      nodes[i].indeg = 0;
      nodes[i].outdeg = 0;
    }

    auto incoming = storage.incoming();
    auto outgoing = storage.outgoing();
    for (uint32_t eid = 0; eid < edges.size(); ++eid) {
      const typename Storage::Edge &edge = edges[eid];

      auto &src = nodes[*edge.src];
      outgoing[src.outgoing + src.outdeg++] = EdgeId{eid};

      auto &dst = nodes[*edge.dst];
      incoming[dst.incoming + dst.indeg++] = EdgeId{eid};
    }

    return Graph{storage};
  }

private:
  struct Edge {
    NodeId src;
    NodeId dst;
    E value;
    W weight;
  };

private:
  Vector<V, allocator> m_nodes;
  Vector<Edge, allocator> m_edges;
};

} // namespace strobe
