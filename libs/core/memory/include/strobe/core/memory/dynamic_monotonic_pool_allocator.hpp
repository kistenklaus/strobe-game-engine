#pragma once

#include "strobe/core/memory/align.hpp"
#include "strobe/core/memory/allocator_traits.hpp"
#include "strobe/core/memory/mallocator.hpp"

#include <algorithm>
#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <ratio>
#include <tracy/Tracy.hpp>
#include <utility>

namespace strobe {

template <Allocator A = Mallocator, typename GrowthFactor = std::ratio<2, 1>>
class DynamicMonotonicPoolResource {
public:
  static_assert(GrowthFactor::num > 0);
  static_assert(GrowthFactor::den > 0);
  static_assert(GrowthFactor::num >= GrowthFactor::den);

  using Self = DynamicMonotonicPoolResource<A, GrowthFactor>;
  using upstream_allocator = A;
  using upstream_traits = AllocatorTraits<upstream_allocator>;

  explicit DynamicMonotonicPoolResource(size_t blockSize, size_t blockAlignment,
                                        const A &upstream = {})
      : m_upstream(upstream),
        m_blockSize(memory::align_up(std::max(blockSize, sizeof(Node)),
                                     std::max(blockAlignment, alignof(Node)))),
        m_blockAlign(std::max(blockAlignment, alignof(Node))),
        m_buffer(nullptr), m_freelist(nullptr) {

    assert(blockSize > 0);
    assert(blockAlignment > 0);
    assert(m_blockSize > 0);
    assert(m_blockAlign > 0);
    assert(std::has_single_bit(blockAlignment));
    assert(std::has_single_bit(m_blockAlign));
  }

  ~DynamicMonotonicPoolResource() { release(); }

  DynamicMonotonicPoolResource(const DynamicMonotonicPoolResource &) = delete;
  DynamicMonotonicPoolResource &
  operator=(const DynamicMonotonicPoolResource &) = delete;

  DynamicMonotonicPoolResource select_on_container_copy_construction() const {
    return DynamicMonotonicPoolResource(m_blockSize, m_blockAlign, m_upstream);
  }

  DynamicMonotonicPoolResource(DynamicMonotonicPoolResource &&other)
      : m_upstream(std::move(other.m_upstream)),
        m_blockSize(std::exchange(other.m_blockSize, 0)),
        m_blockAlign(std::exchange(other.m_blockAlign, 0)),
        m_buffer(std::exchange(other.m_buffer, nullptr)),
        m_freelist(std::exchange(other.m_freelist, nullptr)) {}

  DynamicMonotonicPoolResource &
  operator=(DynamicMonotonicPoolResource &&other) {
    if (this == &other) {
      return *this;
    }

    static_assert(
        upstream_traits::propagate_on_container_move_assignment,
        "Require for upstream allocators, because otherwise would "
        "have to invalidated allocated pointers on move, which breaks the "
        "core requirement of a memory resource.");

    release();
    m_upstream = std::move(other.m_upstream);
    m_blockSize = std::exchange(other.m_blockSize, 0);
    m_blockAlign = std::exchange(other.m_blockAlign, 0);
    m_buffer = std::exchange(other.m_buffer, nullptr);
    m_freelist = std::exchange(other.m_freelist, nullptr);
    return *this;
  }

  [[nodiscard]]
  void *allocate(std::size_t size, std::size_t alignment) {
    assert(size > 0);
    assert(size <= m_blockSize);
    assert(alignment > 0);
    assert(std::has_single_bit(alignment));
    assert(alignment <= m_blockAlign);
    assert((m_blockAlign % alignment) == 0);
    (void)size;
    (void)alignment;
    if (m_freelist == nullptr) {
      allocate_block();
    }
    return popFreelist();
  }

  void deallocate(void *pointer, std::size_t size,
                  std::size_t alignment) noexcept {
    assert(pointer != nullptr);
    assert(size > 0);
    assert(size <= m_blockSize);
    assert(alignment > 0);
    assert(std::has_single_bit(alignment));
    assert(alignment <= m_blockAlign);
    assert((m_blockAlign % alignment) == 0);
    assert(owns(pointer));
    (void)size;
    (void)alignment;
    deallocate(pointer);
  }

  void deallocate(void *pointer) noexcept {
    assert(pointer != nullptr);
    assert(owns(pointer));
    pushFreelist(pointer);
  }

  bool operator==(const DynamicMonotonicPoolResource &other) const noexcept {
    return this == &other;
  }

  bool operator!=(const DynamicMonotonicPoolResource &other) const noexcept =
      default;

  bool owns(const void *pointer) const noexcept {
    if (!pointer) {
      return false;
    }

    const auto address = reinterpret_cast<uintptr_t>(pointer);

    for (Node *block = m_buffer; block; block = block->block.next) {
      const auto begin = reinterpret_cast<uintptr_t>(block);
      const auto end = begin + block->block.blockSize * m_blockSize;

      if (address >= begin + m_blockSize && address < end &&
          (address - begin) % m_blockSize == 0) {
        return true;
      }
    }

    return false;
  }

public:
  void release() noexcept {
    Node *block = m_buffer;
    while (block != nullptr) {
      Node *nextBlock = block->block.next;
      // Deallocate the entire block

      upstream_traits::deallocate(m_upstream, static_cast<void *>(block),
                                  block->block.blockSize * m_blockSize,
                                  m_blockAlign);
      block = nextBlock;
    }
    // Clear all state
    m_buffer = nullptr;
    m_freelist = nullptr;
  }

private:
  union Node {
    struct {
      Node *next;
    } free;
    struct {
      Node *next;
      std::size_t blockSize;
    } block;
    // alignas(BlockAlign) std::byte value[block_size];
  };

  void *popFreelist() {
    void *ptr = reinterpret_cast<void *>(m_freelist);
    m_freelist = m_freelist->free.next;
    return ptr;
  }

  void pushFreelist(void *ptr) {
    Node *node = reinterpret_cast<Node *>(ptr);
    node->free.next = m_freelist;
    m_freelist = node;
  }

  void allocate_block() {
    ZoneScopedN("DynamicMonotonicPoolResource::allocate_block");

    std::size_t nextBlockSize;
    if (m_buffer == nullptr) {
      nextBlockSize = 2;
    } else {
      assert(m_buffer->block.blockSize <=
             std::numeric_limits<std::size_t>::max() / GrowthFactor::num);
      nextBlockSize =
          (m_buffer->block.blockSize * GrowthFactor::num) / GrowthFactor::den;
    }

    assert(nextBlockSize >= 2);

    auto *buffer = static_cast<std::byte *>(upstream_traits::allocate(
        m_upstream, nextBlockSize * m_blockSize, m_blockAlign));

    assert(buffer != nullptr);

    // Initialize the free list, skipping the header slot.
    for (size_t i = 1; i < nextBlockSize; ++i) {
      auto *current = reinterpret_cast<Node *>(buffer + i * m_blockSize);
      auto *next =
          i + 1 < nextBlockSize
              ? reinterpret_cast<Node *>(buffer + (i + 1) * m_blockSize)
              : m_freelist;
      current->free.next = next;
    }

    Node *header = reinterpret_cast<Node *>(buffer);
    header->block.blockSize = nextBlockSize;
    header->block.next = m_buffer;

    m_freelist = reinterpret_cast<Node *>(buffer + m_blockSize);
    m_buffer = header;
  }

private:
  [[no_unique_address]] upstream_allocator m_upstream;
  size_t m_blockSize;
  size_t m_blockAlign;
  Node *m_buffer;   // fwd list of allocated chunks
  Node *m_freelist; // freelist.
};

} // namespace strobe
