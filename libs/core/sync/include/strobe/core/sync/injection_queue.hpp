#pragma once

#include "strobe/core/memory/allocator_traits.hpp"
#include "strobe/core/memory/cache_line.hpp"
#include "strobe/core/sync/allocator.hpp"
#include <atomic>
#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace strobe::sync {

/**
 * \brief Bounded work deque with one owner and multiple thieves.
 * \code{.cpp}
 * class injection_queue;
 * \endcode
 *
 * \attention 1. Only the owner may push or pop. Any thread may steal.
 * \attention 2. The allocator's backing storage must outlive the deque.
 */
class injection_queue {
  using slot = std::atomic<void *>;

public:
  /**
   * \brief Allocates an empty deque.
   * \code{.cpp}
   * explicit injection_queue(allocator_ref alloc, uint32_t capacity) noexcept;
   * injection_queue(const injection_queue &) = delete;
   * injection_queue &operator=(const injection_queue &) = delete;
   * injection_queue(injection_queue &&) = delete;
   * injection_queue &operator=(injection_queue &&) = delete;
   * \endcode
   *
   * \param alloc Allocator that supplies the storage.
   * \param capacity Minimum number of jobs, rounded up to a power of two.
   * \attention 1. The capacity must be at least two, and the rounded
   * capacity must fit in uint32_t.
   */
  explicit injection_queue(allocator_ref alloc, uint32_t capacity) noexcept
      : m_capacity(std::bit_ceil(capacity)), m_mask(m_capacity - 1) {
    assert(m_capacity >= 2);
    m_ringbuffer =
        AllocatorTraits<allocator_ref>::allocate<slot>(alloc, m_capacity);
    assert(m_ringbuffer != nullptr);
    for (uint32_t i = 0; i < m_capacity; ++i) {
      std::construct_at(m_ringbuffer + i, nullptr);
    }
  }

  injection_queue(const injection_queue &) = delete;
  injection_queue &operator=(const injection_queue &) = delete;
  injection_queue(injection_queue &&) = delete;
  injection_queue &operator=(injection_queue &&) = delete;

  /**
   * \brief Adds a job at the owner's end of the deque.
   * \code{.cpp}
   * bool push(void *job) noexcept;
   * \endcode
   *
   * \param job Pointer to the job.
   * \return Whether the job was queued. A full deque returns false.
   * \attention 1. Only the owner may call this function.
   * \attention 2. The job pointer must be non-null.
   */
  bool push(void *job) noexcept {
    assert(job != nullptr);
    const uint64_t bottom = m_bottom.load(std::memory_order_relaxed);
    const uint64_t top = m_top.load(std::memory_order_acquire);
    if (bottom - top >= m_capacity) {
      return false;
    }
    m_ringbuffer[bottom & m_mask].store(job, std::memory_order_relaxed);
    m_bottom.store(bottom + 1, std::memory_order_release);
    return true;
  }

  /**
   * \brief Takes a job from the owner's end of the deque.
   * \code{.cpp}
   * void *pop() noexcept;
   * \endcode
   *
   * \return The claimed job, or nullptr if no job was claimed.
   * \attention 1. Only the owner may call this function.
   */
  void *pop() noexcept {
    uint64_t bottom = m_bottom.load(std::memory_order_relaxed);
    uint64_t top = m_top.load(std::memory_order_relaxed);
    if (bottom <= top) {
      return nullptr;
    }
    bottom -= 1;
    m_bottom.store(bottom, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_seq_cst);
    top = m_top.load(std::memory_order_relaxed);
    const int64_t size =
        static_cast<int64_t>(bottom) - static_cast<int64_t>(top);
    if (size < 0) {
      m_bottom.store(top, std::memory_order_relaxed);
      return nullptr;
    }
    void *result =
        m_ringbuffer[bottom & m_mask].load(std::memory_order_relaxed);
    if (size > 0) {
      return result;
    }

    const uint64_t restored_bottom = bottom + 1;
    if (!m_top.compare_exchange_strong(top, top + 1, std::memory_order_seq_cst,
                                       std::memory_order_relaxed)) {
      m_bottom.store(restored_bottom, std::memory_order_relaxed);
      return nullptr;
    }
    m_bottom.store(restored_bottom, std::memory_order_relaxed);
    return result;
  }

  /**
   * \brief Attempts to take a job from the opposite end of the deque.
   * \code{.cpp}
   * void *steal() noexcept;
   * \endcode
   *
   * \return The claimed job, or nullptr if the deque was empty or a
   * concurrent claim won.
   */
  void *steal() noexcept {
    uint64_t top = m_top.load(std::memory_order_acquire);
    std::atomic_thread_fence(std::memory_order_seq_cst);
    const uint64_t bottom = m_bottom.load(std::memory_order_acquire);
    const int64_t size =
        static_cast<int64_t>(bottom) - static_cast<int64_t>(top);
    if (size <= 0) {
      return nullptr;
    }
    void *job = m_ringbuffer[top & m_mask].load(std::memory_order_relaxed);
    if (!m_top.compare_exchange_strong(top, top + 1, std::memory_order_seq_cst,
                                       std::memory_order_relaxed)) {
      return nullptr;
    }
    return job;
  }

  /**
   * \brief Returns the number of jobs the deque can hold.
   * \code{.cpp}
   * uint32_t capacity() const noexcept;
   * \endcode
   *
   * \return The rounded capacity.
   */
  uint32_t capacity() const noexcept { return m_capacity; }

  /**
   * \brief Returns the bytes needed for the deque's allocation.
   * \code{.cpp}
   * static constexpr std::size_t static_allocation_size(uint32_t capacity);
   * \endcode
   *
   * \param capacity Minimum number of jobs, rounded up to a power of two.
   * \return Number of bytes to reserve.
   * \attention 1. The capacity must be at least two, and the rounded
   * capacity must fit in uint32_t.
   */
  static constexpr std::size_t static_allocation_size(uint32_t capacity) {
    const uint32_t rounded = std::bit_ceil(capacity);
    assert(rounded >= 2);
    return sizeof(slot) * rounded;
  }

  /**
   * \brief Returns the alignment needed for the deque's allocation.
   * \code{.cpp}
   * static constexpr std::size_t static_allocation_alignment();
   * \endcode
   *
   * \return Required alignment in bytes.
   */
  static constexpr std::size_t static_allocation_alignment() {
    return alignof(slot);
  }

private:
  uint32_t m_capacity;
  uint32_t m_mask;
  alignas(memory::cache_line) std::atomic<uint64_t> m_top{0};
  alignas(memory::cache_line) std::atomic<uint64_t> m_bottom{0};
  slot *m_ringbuffer = nullptr;
};

} // namespace strobe::sync
