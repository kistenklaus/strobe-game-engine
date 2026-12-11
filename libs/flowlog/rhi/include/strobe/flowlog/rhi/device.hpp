#pragma once

#include "strobe/flowlog/flowlog.hpp"
#include "strobe/flowlog/rhi/buffer.hpp"
#include "strobe/flowlog/rhi/types/buffer_info.hpp"
#include "strobe/rhi/objects/device.hpp"

namespace strobe::flowlog {

class Device {
public:
  using runtime_type = rhi::Device;
  Device(Object<const rhi::Device *> obj) : m_object(obj) {}

  Buffer create_buffer(const BufferInfo &info) noexcept {
    Object<rhi::Buffer> object = flowlog::static_op(
        [](const rhi::Device *const &device,
           const rhi::BufferInfo &info) noexcept -> rhi::Buffer {
          return device->create_buffer(info);
        },
        m_object, info);
    return Buffer{object};
  }

private:
  Object<const rhi::Device *> m_object;
};

} // namespace strobe::flowlog
