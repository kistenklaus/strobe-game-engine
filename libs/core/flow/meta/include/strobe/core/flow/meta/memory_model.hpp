#pragma once

#include "strobe/core/flow/meta/entity.hpp"
#include "strobe/core/flow/meta/relation.hpp"
#include <concepts>
namespace strobe::flow::meta {

class MemoryModel {
public:

  flow::meta::Entity let();

  template <std::convertible_to<Entity>... Entities>
    requires(sizeof...(Entities) > 0)
  flow::meta::Relation let(Entities &&...args);





  template<typename...Args>
  MemoryModel& given(Args... args);

  template<typename...Args>
  MemoryModel& when(Args... args);
  
  template<typename...Args>
  MemoryModel& then(Args... args);
};

}; // namespace strobe::flow::meta
