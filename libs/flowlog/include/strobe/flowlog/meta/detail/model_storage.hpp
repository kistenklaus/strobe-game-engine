#pragma once

#include "strobe/flowlog/meta/detail/allocator.hpp"
#include "strobe/flowlog/meta/detail/entity_storage.hpp"
#include "strobe/flowlog/meta/detail/entity_type_id.hpp"
#include "strobe/core/containers/linear_map.hpp"

namespace strobe::flowlog::meta::detail {

struct ModelStorage {
  [[no_unique_address]] detail::allocator_ref alloc;
  detail::engine_t engine;
  LinearMap<detail::entity_type_id,
            Box<detail::EntityStorage, detail::allocator_ref>,
            detail::allocator_ref>
      entityStorage;

  template <detail::entity E> detail::EntityStorage *get_entity_storage() {
    detail::entity_type_id eid = detail::get_entity_type_id<E>();
    auto it = entityStorage.find(eid);
    if (it == entityStorage.end()) {
      auto box = make_box<detail::EntityStorage, detail::allocator_ref>(
          alloc, alloc, std::in_place_type_t<E>{});
      it = entityStorage.insert(eid, std::move(box)).first;
    }
    return (*it).second.get();
  }

  explicit ModelStorage(const detail::allocator_ref &alloc)
      : alloc(alloc), engine(alloc), entityStorage(alloc) {}
};

} // namespace strobe::flowlog::meta::detail
