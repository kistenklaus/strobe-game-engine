#pragma once

#include "strobe/core/containers/linear_map.hpp"
#include "strobe/core/logic/engine.hpp"
#include "strobe/core/logic/variable.hpp"
#include "strobe/core/memory/allocator_traits.hpp"
#include "strobe/core/memory/box.hpp"
#include "strobe/core/type_traits/call_operator_traits.hpp"
#include "strobe/flowlog/meta/any.hpp"
#include "strobe/flowlog/meta/detail/allocator.hpp"
#include "strobe/flowlog/meta/detail/concepts.hpp"
#include "strobe/flowlog/meta/detail/entity_storage.hpp"
#include "strobe/flowlog/meta/detail/entity_type_id.hpp"
#include "strobe/flowlog/meta/detail/model_storage.hpp"
#include "strobe/flowlog/meta/entity.hpp"
#include "strobe/flowlog/meta/relation.hpp"
#include <type_traits>

// NOTE: keep those includes!!
#include "strobe/flowlog/meta/detail/clause.hpp"
#include "strobe/flowlog/meta/detail/conjunction.hpp"
#include "strobe/flowlog/meta/detail/fact.hpp"
#include "strobe/flowlog/meta/detail/imply.hpp"

namespace strobe::flowlog::meta {

class Model {
public:
  Model(const detail::allocator &alloc = {}) noexcept
      : m_alloc(alloc),
        m_storage(make_box<detail::ModelStorage, detail::allocator_ref>(
            &m_alloc, &m_alloc)) {}

  template <typename... Args>
    requires(std::is_base_of_v<Entity, Args> && ...)
  Relation<Args...> def() noexcept {
    constexpr uint32_t Arity = sizeof...(Args);
    logic::Predicate predicate = m_storage->engine.predicate(Arity);
    return Relation<Args...>{
        predicate,
        m_storage.get(),
    };
  }

  template <detail::entity E, typename... Args> E *let(Args &&...args) {
    logic::Constant constant = m_storage->engine.constant();
    detail::EntityStorage *entityStorage = m_storage->get_entity_storage<E>();
    E *entity = entityStorage->emplace<E>(std::forward<Args>(args)...);
    detail::ExtractEntity::set_constant(entity, constant);
    return entity;
  }

  template <typename Fn> void given(Fn &&fn) {
    // Types<Args...>
    using TypeArgs = call_operator_argument_types_t<Fn>;
    [&]<typename... Anys>(Types<Anys...>) {
      auto variables = std::tuple{([&]<typename Any>() -> Any {
        static_assert(detail::any<Any>);
        logic::Variable var = m_storage->engine.variable();
        return Any{var};
      }.template operator()<Anys>())...};
      std::apply(fn, variables);
    }(TypeArgs{});
  }

  template <detail::entity E> [[nodiscard]] span<E *const> all_of() {
    return m_storage->get_entity_storage<E>()->template all<E>();
  }

  size_t cacheUsage() { return m_storage->engine.tableCacheUsage(); }

private:
  [[no_unique_address]] detail::allocator m_alloc;
  Box<detail::ModelStorage, detail::allocator_ref> m_storage;
};

} // namespace strobe::flowlog::meta
