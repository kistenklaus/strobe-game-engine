#pragma once

#include "strobe/core/memory/allocator_traits.hpp"
#include "strobe/core/memory/cache_line.hpp"
#include "strobe/core/sync/allocator.hpp"
#include "strobe/core/sync/injection_queue.hpp"
#include <atomic>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <type_traits>
namespace strobe::sync {

class WorkerQueue {
public:
  static constexpr size_t ITEM_CHUNK_SIZE = 32;

public: // public types
  using allocator = strobe::sync::allocator_ref;
  using allocator_traits = AllocatorTraits<allocator>;
  using job = void;

  class Pool;

  struct item {
    friend class WorkerQueue;
    friend class Pool;
    // completely opaque handle.
  private:
    job *m_job;
    item *m_next;
    Pool *m_pool;
  };

  static_assert(std::is_trivially_constructible_v<item>);
  static_assert(std::is_trivially_destructible_v<item>);

  class Pool {
  public:
    Pool() noexcept = default;

    Pool(const Pool &) = delete;
    Pool &operator=(const Pool &) = delete;
    Pool(Pool &&) = delete;
    Pool &operator=(Pool &&) = delete;

    // Owner-only.
    item *allocate(allocator alloc) {
      item *head = m_freelist.load(std::memory_order_acquire);
      while (head != nullptr) {
        item *next = head->m_next;
        if (m_freelist.compare_exchange_weak(head, next,
                                             std::memory_order_acquire,
                                             std::memory_order_relaxed)) {
          head->m_next = nullptr;
          head->m_job = nullptr;
          return head;
        }
      }
      item *chunk =
          allocator_traits::template allocate<item>(alloc, ITEM_CHUNK_SIZE);

      assert(chunk != nullptr);
      for (uint32_t i = 0; i < ITEM_CHUNK_SIZE; ++i) {
        chunk[i].m_pool = this;
      }
      item *result = chunk;
      result->m_job = nullptr;
      result->m_next = nullptr;

      static_assert(ITEM_CHUNK_SIZE > 1);
      item *first_free = chunk + 1;
      for (uint32_t i = 1; i + 1 < ITEM_CHUNK_SIZE; ++i) {
        chunk[i].m_next = chunk + i + 1;
      }
      item *last = chunk + ITEM_CHUNK_SIZE - 1;
      head = m_freelist.load(std::memory_order_relaxed);
      do {
        last->m_next = head;
      } while (!m_freelist.compare_exchange_weak(head, first_free,
                                                 std::memory_order_release,
                                                 std::memory_order_relaxed));

      return result;
    }

  private:
    friend class WorkerQueue;

    // Thread-safe.
    void deallocate(item *node) noexcept {
      assert(node != nullptr);
      assert(node->m_pool == this);
      item *head = m_freelist.load(std::memory_order_relaxed);
      do {
        node->m_next = head;
      } while (!m_freelist.compare_exchange_weak(
          head, node, std::memory_order_release, std::memory_order_relaxed));
    }

  private:
    alignas(memory::cache_line) std::atomic<item *> m_freelist = nullptr;
  };

private: // <- private types
  struct MPSCInbox {
    // thread-safe
    void push(item *node) noexcept {
      assert(node != nullptr);

      item *head = m_head.load(std::memory_order_relaxed);
      do {
        node->m_next = head;
      } while (!m_head.compare_exchange_weak(
          head, node, std::memory_order_release, std::memory_order_relaxed));
    }

    // thread-safe
    void push_list(item *first, item *last) noexcept {
      assert(first != nullptr);
      assert(last != nullptr);
      assert(last->m_next == nullptr);

      item *head = m_head.load(std::memory_order_relaxed);
      do {
        last->m_next = head;
      } while (!m_head.compare_exchange_weak(
          head, first, std::memory_order_release, std::memory_order_relaxed));
    }

    // owner-only
    item *pop_all() noexcept {
      return m_head.exchange(nullptr, std::memory_order_acquire);
    }

  private:
    alignas(memory::cache_line) std::atomic<item *> m_head = nullptr;
  };

public:
  WorkerQueue(allocator alloc, uint32_t dequeCapacity)
      : m_inbox(), m_pending(nullptr), m_deque(alloc, dequeCapacity) {}

  bool submit_local(job *job) noexcept {
    assert(job != nullptr);
    return m_deque.push(job);
  }

  // owner-only.
  void submit_local(item *node, job *job) noexcept {
    assert(node != nullptr);
    assert(job != nullptr);
    assert(node->m_pool != nullptr);

    node->m_job = job;
    node->m_next = m_pending;
    m_pending = node;
  }

  // thread-safe.
  void submit(item *node, job *job) noexcept {
    assert(node != nullptr);
    assert(job != nullptr);
    assert(node->m_pool != nullptr);
    node->m_job = job;
    node->m_next = nullptr;
    m_inbox.push(node);
  }

  // owner-only
  job *pop() noexcept {
    if (job *job = m_deque.pop()) {
      return job;
    }
    if (m_pending == nullptr) {
      m_pending = m_inbox.pop_all();
    }
    item *node = m_pending;
    while (node != nullptr) {
      item *next = node->m_next;
      job *job = node->m_job;
      assert(job != nullptr);
      if (!m_deque.push(job)) {
        m_pending = node;
        return m_deque.pop();
      }
      node->m_job = nullptr;
      node->m_next = nullptr;
      node->m_pool->deallocate(node);
      node = next;
    }
    m_pending = nullptr;
    return m_deque.pop();
  }

  // thief-safe.
  job *steal() noexcept { return m_deque.steal(); }

private:
  MPSCInbox m_inbox;
  item *m_pending;
  injection_queue m_deque;

public: // allocation info.
  static constexpr size_t static_allocation_size(uint32_t dequeCapacity) {
    return injection_queue::static_allocation_size(dequeCapacity);
  }

  static constexpr size_t static_allocation_alignment() {
    return injection_queue::static_allocation_alignment();
  }

  static constexpr size_t dynamic_allocation_size() {
    return sizeof(item) * ITEM_CHUNK_SIZE;
  }
  static constexpr size_t dynamic_allocation_alignment() {
    return alignof(item *);
  }
};

} // namespace strobe::sync
