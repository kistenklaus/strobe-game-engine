#pragma once

#include "strobe/flowlog/flowlog.hpp"
#include "strobe/rhi/objects/buffer.hpp"

namespace strobe::flowlog {

class Buffer {
public:
  friend class Device;

  using runtime_type = rhi::Buffer;
  explicit operator Object<runtime_type>() const noexcept { return m_object; }

private:
  explicit Buffer(Object<runtime_type> obj) noexcept : m_object(obj) {}
  Object<rhi::Buffer> m_object;
};

} // namespace strobe::flowlog
