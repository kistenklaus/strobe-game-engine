#include "strobe/flowlog/rhi/command_pool.hpp"
#include "strobe/flowlog/frontend/intrinsics/rhi.hpp"
#include "strobe/flowlog/rhi/command_buffer.hpp"

namespace strobe::flowlog {

CommandBuffer CommandPool::alloc() noexcept {
  auto cmdbuf = intrinsics::decl_cmdbuf();
  const auto object =
      flowlog::op([](rhi::CommandPool &pool) noexcept { return pool.alloc(); },
                  m_context->object);
  return CommandBuffer{*this, cmdbuf, object};
}

} // namespace strobe::flowlog
