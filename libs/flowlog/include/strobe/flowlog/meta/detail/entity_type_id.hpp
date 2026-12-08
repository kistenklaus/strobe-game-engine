#pragma once

#include "strobe/flowlog/meta/detail/concepts.hpp"
#include <cstdint>
namespace strobe::flowlog::meta::detail {

using entity_type_id = uint64_t;

inline entity_type_id next_entity_type_id() {
  static entity_type_id next{0};
  return next++;
}

template <detail::entity E> inline entity_type_id get_entity_type_id() {
  static entity_type_id id{
      next_entity_type_id(),
  };
  return id;
}

} // namespace strobe::flowlog::meta::detail
