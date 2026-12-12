#pragma once

#include "strobe/core/memory/rc.hpp"
#include "strobe/flowlog/flowlog.hpp"
#include "strobe/flowlog/frontend/intrinsics/rhi.hpp"
#include "strobe/flowlog/lang/inttypes.hpp"
#include "strobe/flowlog/rhi/buffer.hpp"
#include "strobe/flowlog/rhi/command_pool.hpp"
#include "strobe/flowlog/rhi/compute_shader.hpp"
#include "strobe/flowlog/rhi/detail/descriptor_record.hpp"
#include "strobe/flowlog/rhi/resource_descriptor.hpp"
#include "strobe/rhi/objects/buffer.hpp"
#include "strobe/rhi/objects/command_buffer.hpp"
#include "strobe/rhi/objects/resource_descriptor.hpp"
#include "strobe/rhi/types/pipeline_barrier.hpp"
#include <X11/X.h>
#include <optional>
#include <utility>

namespace strobe::flowlog {

class CommandBuffer {
public:
  friend class CommandPool;
  friend class Queue;
  using runtime_type = rhi::CommandBuffer;

  CommandBuffer() noexcept : m_context() {}

  explicit operator Object<runtime_type>() const noexcept {
    assert(m_context);
    return m_context->object;
  }

  void begin() noexcept {
    assert(m_context);
    flowlog::op(
        [](rhi::CommandBuffer &cmd, rhi::CommandPool &) {
          cmd.begin(); //
        },
        m_context->object, m_context->pool);
  }

  void end() noexcept {
    assert(m_context);
    flowlog::op(
        [](rhi::CommandBuffer &cmd, rhi::CommandPool &) {
          cmd.end(); //
        },
        m_context->object, m_context->pool);
  }

  void bind_shader(ComputeShader shader) noexcept {
    assert(m_context);
    // TODO use spirv-reflection to update pipeline state.
    flowlog::op(
        [](rhi::CommandBuffer &cmd, const rhi::ComputeShader &shader,
           rhi::CommandPool &) {
          cmd.bind_shader(shader); //
        },
        m_context->object, shader, m_context->pool);
  }

  void push(uint32_t offset, ResourceDescriptor descriptor) noexcept {
    assert(offset < 128);
    assert(offset % sizeof(uint32_t) == 0);
    assert(m_context);
    const uint32_t index = offset / sizeof(uint32_t);
    m_context->state.pushed_descriptors[index] = descriptor.m_context->record;
    flowlog::op(
        [](rhi::CommandBuffer &cmd, const uint32_t &offset,
           const rhi::ResourceDescriptor &descriptor, rhi::CommandPool &) {
          cmd.push(offset, descriptor); //
        },
        m_context->object, u32{offset}, descriptor, m_context->pool);
  }

  void dispatch(flowlog::u32 groupX, flowlog::u32 groupY = 1,
                flowlog::u32 groupZ = 1) noexcept {
    assert(m_context);

    { // NOTE: Temporarily stupid access generation.
      // TODO derive access from SPIR-V reflection
      const auto &pcs = m_context->state.pushed_descriptors;
      for (const auto &pc : pcs) {
        // TODO: derive what push constant range is accessed as descriptors.
        if (!pc.has_value()) {
          continue;
        }
        constexpr auto access = static_cast<intrinsics::Access>(
            intrinsics::shader_storage_read | intrinsics::shader_storage_write);

        switch (pc->type()) {
        case rhi::DescriptorType::storage_buffer:
          intrinsics::buffer_access(m_context->cmdbuf, pc->buffer(),
                                    intrinsics::compute_shader, access);
          break;
        case rhi::DescriptorType::uniform_buffer:
          fmt::println("not-implemented");
          std::terminate();
        default:
          std::unreachable();
        }
      }
    }

    flowlog::op(
        [](rhi::CommandBuffer &cmd, const uint32_t &groupX,
           const uint32_t &groupY, const uint32_t &groupZ, rhi::CommandPool &) {
          cmd.dispatch(groupX, groupY, groupZ); //
        },
        m_context->object, groupX, groupY, groupZ, m_context->pool);
  }

  void barrier() const noexcept {
    assert(m_context);
    auto barrier_info = Object<intrinsics::barrier_info>::_from_location(
        intrinsics::barrier_at(m_context->cmdbuf));

    flowlog::op(
        [](rhi::CommandBuffer &cmd, const intrinsics::barrier_info &barrier,
           rhi::CommandPool &) {
          if (barrier.active) {
            static_assert(std::to_underlying(rhi::PipelineStage::all_commands) ==
                          intrinsics::all_commands);
            static_assert(std::to_underlying(rhi::Access::memory_read) ==
                          intrinsics::memory_read);
            static_assert(std::to_underlying(rhi::Access::memory_write) ==
                          intrinsics::memory_write);
            const rhi::MemoryBarrier memory{
                .srcStage = static_cast<rhi::PipelineStage>(barrier.src_stage),
                .srcAccess = static_cast<rhi::Access>(barrier.src_access),
                .dstStage = static_cast<rhi::PipelineStage>(barrier.dst_stage),
                .dstAccess = static_cast<rhi::Access>(barrier.dst_access),
            };
            cmd.pipeline_barrier({.memoryBarriers = {&memory, 1},
                                  .bufferBarriers = {},
                                  .imageBarriers = {}});
          }
        },
        m_context->object, barrier_info, m_context->pool);
  }

private:
  struct State {
    std::optional<ComputeShader> bound_cs = std::nullopt;
    std::array<std::optional<detail::DescriptorRecord>,
               128 / sizeof(std::uint32_t)>
        pushed_descriptors{};
  };

  struct Context {
    CommandPool pool;
    intrinsics::cmdbuf cmdbuf;
    Object<rhi::CommandBuffer> object;
    State state{};
  };

  explicit CommandBuffer(CommandPool pool, intrinsics::cmdbuf cmdbuf,
                         Object<rhi::CommandBuffer> object) noexcept
      : m_context(make_rc<Context>(pool, cmdbuf, object)) {}

  Rc<Context> m_context;
};

} // namespace strobe::flowlog
