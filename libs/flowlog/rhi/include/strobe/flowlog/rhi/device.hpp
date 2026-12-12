#pragma once

#include "strobe/flowlog/flowlog.hpp"
#include "strobe/flowlog/frontend/intrinsics/rhi.hpp"
#include "strobe/flowlog/rhi/buffer.hpp"
#include "strobe/flowlog/rhi/command_pool.hpp"
#include "strobe/flowlog/rhi/compute_shader.hpp"
#include "strobe/flowlog/rhi/queue.hpp"
#include "strobe/flowlog/rhi/resource_descriptor.hpp"
#include "strobe/flowlog/rhi/types/buffer_info.hpp"
#include "strobe/flowlog/rhi/types/resource_descriptor_info.hpp"
#include "strobe/rhi/objects/device.hpp"
#include "strobe/rhi/types/compute_shader_info.hpp"
#include "strobe/rhi/types/queue_flags.hpp"
#include "strobe/rhi/types/resource_descriptor_info.hpp"

namespace strobe::flowlog {

class Device {
public:
  using runtime_type = rhi::Device;

  Device() noexcept : m_context() {}

  static Device external(std::string_view name) noexcept {
    auto external = flowlog::external<const rhi::Device *>(name);
    auto object = static_op(
        [](const rhi::Device *const &external) { return *external; }, external);
    return Device{object};
  }

  explicit operator Object<rhi::Device>() const noexcept {
    assert(m_context);
    return m_context->object;
  }

  explicit operator bool() const noexcept {
    return static_cast<bool>(m_context);
  }

  Buffer create_buffer(const BufferInfo &info) const noexcept {
    assert(m_context);
    intrinsics::buffer buffer = intrinsics::decl_buffer();
    auto lifetime = Object<intrinsics::lifetime>::_from_location(
        intrinsics::lifetime_of(buffer));

    Object<rhi::Buffer> object = flowlog::static_op(
        [](const rhi::Device &device, const rhi::BufferInfo &info,
           const intrinsics::lifetime &lifetime) noexcept -> rhi::Buffer {
          return device.create_buffer(info, {
                                                .begin = lifetime.begin,
                                                .end = lifetime.end,
                                            });
        },
        m_context->object, info, lifetime);
    intrinsics::bind_buffer(buffer, object._location());

    return Buffer{buffer, object};
  }

  ComputeShader
  create_compute_shader(const rhi::ComputeShaderInfo &info) const noexcept {
    assert(m_context);
    auto object = flowlog::static_op(
        [](const rhi::Device &device,
           const rhi::ComputeShaderInfo &info) noexcept {
          return device.create_compute_shader(info);
        },
        m_context->object, Object<rhi::ComputeShaderInfo>{info});
    return ComputeShader{object};
  }

  CommandPool create_cmdpool() const noexcept {
    assert(m_context);
    auto object = static_op(
        [](const rhi::Device &device) { return device.create_cmdpool(); },
        m_context->object);
    return CommandPool{object};
  }

  ResourceDescriptor
  create_storage_buffer_descriptor(const StorageBufferDescriptorInfo &info) {
    assert(info.buffer);
    assert(m_context);
    intrinsics::buffer buffer = info.buffer.m_context->buffer;
    auto object = static_op(
        [](const rhi::Device &device, const rhi::Buffer &buffer,
           const uint64_t &size, const uint64_t &offset) {
          return device.create_storage_buffer_descriptor({
              .buffer = buffer,
              .size = size,
              .offset = offset,
          });
        },
        m_context->object, info.buffer, info.size, info.offset);
    intrinsics::bind_buffer_descriptor(buffer, object._location());
    return ResourceDescriptor{
        object, detail::DescriptorRecord::StorageDescriptorRecord(buffer)};
  }

  Queue get_queue(rhi::QueueFlags flags = rhi::QueueFlags::graphics |
                                          rhi::QueueFlags::compute |
                                          rhi::QueueFlags::transfer) {
    assert(m_context);
    auto object = static_op(
        [](const rhi::Device &device, const rhi::QueueFlags &flags) {
          return device.get_queue(flags);
        },
        m_context->object, Object<rhi::QueueFlags>{flags});
    auto queue = intrinsics::decl_queue(); 
    return Queue{object, queue};
  }

private:
  struct Context {
    Object<rhi::Device> object;
  };

  explicit Device(Object<rhi::Device> object) noexcept
      : m_context(make_rc<Context>(object)) {}

  Rc<Context> m_context;
};

} // namespace strobe::flowlog
