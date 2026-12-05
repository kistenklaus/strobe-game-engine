#pragma once

#include "strobe/core/containers/span.hpp"
#include "strobe/core/graph/edge_id.hpp"
#include "strobe/core/graph/node_id.hpp"
#include "strobe/core/memory/align.hpp"
#include "strobe/core/memory/allocator_traits.hpp"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <type_traits>
namespace strobe::graph::detail {

template <typename V, typename E, typename W, typename A> class GraphStorage {
public:
  using allocator = std::remove_cvref_t<A>;
  using allocator_traits = AllocatorTraits<allocator>;

  explicit GraphStorage(void *memory)
      : m_memory(static_cast<std::byte *>(memory)) {}

  ~GraphStorage() noexcept { release(); }

  GraphStorage(const GraphStorage &o) noexcept : m_memory(o.m_memory) {
    retain();
  }
  GraphStorage &operator=(const GraphStorage &o) noexcept {
    if (this == &o) {
      return *this;
    }
    release();
    m_memory = o.m_memory;
    retain();
    return *this;
  }

  GraphStorage(GraphStorage &&) = delete;
  GraphStorage &operator=(GraphStorage &&) = delete;

  void release() {
    if (header().refCount.fetch_sub(1, std::memory_order_acq_rel) == 1) {
      allocator alloc = std::move(header().alloc);
      const size_t sz = header().size;
      auto nodes = this->nodes();
      auto edges = this->edges();

      std::destroy_n(nodes.begin(), nodes.size());
      std::destroy_n(edges.begin(), edges.size());

      auto header = reinterpret_cast<const Header *>(m_memory);
      std::destroy_at(header);

      constexpr size_t alignment =
          std::max(std::max(alignof(Header), alignof(Edge)), alignof(Node));

      allocator_traits::deallocate(alloc, m_memory, sz, alignment);
    }
  }

  void retain() { header().refCount.fetch_add(1, std::memory_order_relaxed); }

  struct Header {
    uint32_t nodeCount;
    uint32_t edgeCount;

    size_t size;
    size_t incomingOffset;

    std::atomic<size_t> refCount = 1;

    [[no_unique_address]] allocator alloc;

    explicit Header(allocator &&alloc) : alloc(std::move(alloc)) {}
  };
  struct Node {
    uint32_t indeg;
    uint32_t incoming;
    uint32_t outdeg;
    uint32_t outgoing;
    [[no_unique_address]] V value;
  };
  struct Edge {
    NodeId src;
    NodeId dst;
    [[no_unique_address]] E value;
    [[no_unique_address]] W weight;
  };

  Header &header() noexcept { return *reinterpret_cast<Header *>(m_memory); }
  const Header &header() const noexcept { return *reinterpret_cast<const Header *>(m_memory); }

  span<Node> nodes() noexcept {
    Node *ptr = reinterpret_cast<Node *>(m_memory + sizeof(Header));
    return span{ptr, header().nodeCount};
  }

  span<const Node> nodes() const noexcept {
    const Node *ptr = reinterpret_cast<const Node *>(m_memory + sizeof(Header));
    return span{ptr, header().nodeCount};
  }

  span<Edge> edges() noexcept {
    Edge *ptr = reinterpret_cast<Edge *>(
        m_memory +
        (header().incomingOffset - header().edgeCount * sizeof(Edge)));
    return span{ptr, header().edgeCount};
  }

  span<const Edge> edges() const noexcept {
    const Edge *ptr = reinterpret_cast<const Edge *>(
        m_memory +
        (header().incomingOffset - header().edgeCount * sizeof(Edge)));
    return span{ptr, header().edgeCount};
  }

  span<EdgeId> incoming() noexcept {
    EdgeId *ptr =
        reinterpret_cast<EdgeId *>(m_memory + header().incomingOffset);
    return span{ptr, header().edgeCount};
  }

  span<const EdgeId> incoming() const noexcept {
    const EdgeId *ptr =
        reinterpret_cast<const EdgeId *>(m_memory + header().incomingOffset);
    return span{ptr, header().edgeCount};
  }

  span<EdgeId> outgoing() noexcept {
    EdgeId *ptr =
        reinterpret_cast<EdgeId *>(m_memory + header().incomingOffset +
                                   sizeof(EdgeId) * header().edgeCount);
    return span{ptr, header().edgeCount};
  }

  span<const EdgeId> outgoing() const noexcept {
    const EdgeId *ptr =
        reinterpret_cast<const EdgeId *>(m_memory + header().incomingOffset +
                                   sizeof(EdgeId) * header().edgeCount);
    return span{ptr, header().edgeCount};
  }

private:
  std::byte *m_memory;
};

template <typename V, typename E, typename W, typename A>
struct GraphStorageLayout {
  static constexpr GraphStorageLayout create(uint32_t nodeCount,
                                             uint32_t edgeCount) noexcept {
    using Storage = GraphStorage<V, E, W, A>;

    size_t nodeOffset = sizeof(typename Storage::Header);

    size_t edgeOffset =
        memory::align_up(nodeOffset, alignof(typename Storage::Node));
    edgeOffset += sizeof(typename Storage::Node) * nodeCount;

    size_t incomingOffset = edgeOffset;
    incomingOffset += sizeof(typename Storage::Edge) * edgeCount;

    size_t outgoingOffset = incomingOffset;
    outgoingOffset += sizeof(EdgeId) * edgeCount;

    size_t allocationSize = memory::align_up(outgoingOffset, sizeof(EdgeId));
    allocationSize += sizeof(EdgeId) * edgeCount;

    constexpr size_t alignment =
        std::max(std::max(alignof(typename Storage::Header),
                          alignof(typename Storage::Edge)),
                 alignof(typename Storage::Node));

    allocationSize = memory::align_up(allocationSize, alignment);

    return GraphStorageLayout{
        .allocationSize = allocationSize,
        .allocationAlignment = alignment,
        .nodeOffset = nodeOffset,
        .edgeOffset = edgeOffset,
        .incomingOffet = incomingOffset,
        .outgoingOffset = outgoingOffset,
    };
  }

  size_t allocationSize;
  size_t allocationAlignment;
  size_t nodeOffset;
  size_t edgeOffset;
  size_t incomingOffet;
  size_t outgoingOffset;
};

} // namespace strobe::graph::detail
