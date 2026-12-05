#pragma once

#include "strobe/core/logic/constant.hpp"

namespace strobe::flowlog {

namespace detail {
class ExtractEntity;
} // namespace detail

class Entity {
public:
  friend class detail::ExtractEntity;

private:
  uint64_t m_constantId = 0;
};

namespace detail {
class ExtractEntity {
public:
  [[nodiscard]] logic::Constant static extract_const(
      flowlog::Entity *entity) noexcept {
    return logic::detail::make_constant(entity->m_constantId);
  }
  static void set_constant(flowlog::Entity *entity,
                           logic::Constant constant) noexcept {
    entity->m_constantId = logic::detail::get_id(constant);
  }
};
} // namespace detail

} // namespace strobe::flowlog
