#pragma once

#include "strobe/core/memory/rc.hpp"
#include "strobe/flowlog/flowlog.hpp"
#include "strobe/rhi/objects/command_pool.hpp"

namespace strobe::flowlog {

class CommandBuffer;

class CommandPool {
public:
  friend class Device;
  friend class CommandBuffer;
  using runtime_type = rhi::CommandPool;

  static CommandPool external(std::string_view name) noexcept {
    auto external = flowlog::external<const rhi::CommandPool *>(name);
    auto object = flowlog::static_op(
        [](const rhi::CommandPool *const &external) { return *external; },
        external);
    CommandPool pool{object};
    pool.m_context->discard_location = false;
    return pool;
  }

  explicit operator Object<runtime_type>() const noexcept {
    return m_context->object;
  }

  CommandBuffer alloc() noexcept;

private:
  struct Context {
    Object<rhi::CommandPool> object;
    bool discard_location = true;

    ~Context() noexcept {
      if (discard_location) {
        flowlog::discard(object);
      }
    }
  };

  explicit CommandPool(Object<rhi::CommandPool> object) noexcept
      : m_context(make_rc<Context>(object)) {}

  Rc<Context> m_context;
};

} // namespace strobe::flowlog
