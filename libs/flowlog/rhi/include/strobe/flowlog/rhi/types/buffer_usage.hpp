#pragma once

#include "strobe/flowlog/flowlog.hpp"
#include "strobe/rhi/types/buffer_info.hpp"

namespace strobe::flowlog {

class BufferUsage {
public:
  using runtime_type = rhi::BufferUsage;
  BufferUsage(rhi::BufferUsage usage) : m_object(usage) {}

  explicit operator Object<runtime_type>() const noexcept { return m_object; }

private:
  Object<rhi::BufferUsage> m_object;
};

} // namespace strobe::flowlog
