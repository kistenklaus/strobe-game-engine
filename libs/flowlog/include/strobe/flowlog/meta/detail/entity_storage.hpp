#pragma once

#include "strobe/core/containers/vector.hpp"
#include "strobe/core/memory/dynamic_monotonic_pool_allocator.hpp"
#include "strobe/flowlog/meta/detail/allocator.hpp"
#include "strobe/flowlog/meta/detail/concepts.hpp"
#include "strobe/flowlog/meta/entity.hpp"
#include <algorithm>
#include <memory>
#include <utility>
namespace strobe::flowlog::meta::detail {

class EntityStorage {
public:
  template <detail::entity E>
  explicit EntityStorage(const detail::allocator_ref &alloc,
                         std::in_place_type_t<E>) noexcept
      : m_alloc(alloc), m_pool(sizeof(E), alignof(E), alloc), m_stable(alloc),
        m_entity_destructor([](void *raw) noexcept {
          auto *ptr = static_cast<E *>(raw);
          std::destroy_at(ptr);
        }) {}

  ~EntityStorage() noexcept {
    for (void *raw : m_stable) {
      m_entity_destructor(raw);
      m_pool.deallocate(raw);
    }
  }

  template <detail::entity E, typename... Args>
  [[nodiscard]] E *emplace(Args &&...args) noexcept {
    void *raw = m_pool.allocate(sizeof(E), alignof(E));
    auto *ptr = static_cast<E *>(raw);
    std::construct_at(ptr, std::forward<Args>(args)...);
    m_stable.push_back(raw);
    return ptr;
  }

  template <detail::entity E>
  [[nodiscard]] E *find(logic::Constant constant) const noexcept {
    auto it = std::ranges::lower_bound(
        m_stable, constant, std::less<logic::Constant>{},
        [](void *raw) noexcept -> logic::Constant {
          return ExtractEntity::extract_const(static_cast<E *>(raw));
        });

    if (it == m_stable.end()) {
      return nullptr;
    }
    E *ptr = static_cast<E *>(*it);
    if (ExtractEntity::extract_const(ptr) != constant) {
      return nullptr;
    }
    return ptr;
  }

  template <detail::entity E>
  [[nodiscard]] span<E *const> all() const noexcept {
    return span{reinterpret_cast<E *const *>(m_stable.data()), m_stable.size()};
  }

private:
  [[no_unique_address]] detail::allocator_ref m_alloc;
  DynamicMonotonicPoolResource<detail::allocator_ref> m_pool;
  Vector<void *, detail::allocator_ref> m_stable;
  void (*m_entity_destructor)(void *);
};

} // namespace strobe::flowlog::meta::detail
