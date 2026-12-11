#pragma once

#include "strobe/flowlog/flowlog.hpp"
#include "strobe/rhi/types/memory_usage.hpp"

namespace strobe::flowlog {

class MemoryUsage {
public:
  using runtime_type = rhi::MemoryUsage;
  MemoryUsage(rhi::MemoryUsage usage) : m_object(usage) {}

  explicit operator Object<runtime_type>() const noexcept { return m_object; }

private:
  Object<rhi::MemoryUsage> m_object;
};

} // namespace strobe::flowlog
