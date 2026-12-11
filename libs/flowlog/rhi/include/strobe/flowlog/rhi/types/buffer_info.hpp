#pragma once

#include "strobe/flowlog/flowlog.hpp"
#include "strobe/flowlog/lang/inttypes.hpp"
#include "strobe/flowlog/rhi/types/buffer_usage.hpp"
#include "strobe/flowlog/rhi/types/memory_usage.hpp"
#include "strobe/rhi/types/buffer_info.hpp"

namespace strobe::flowlog {

class BufferInfo {
public:
  using runtime_type = rhi::BufferInfo;
  BufferInfo(const rhi::BufferInfo &info) : m_object(info) {}
  BufferInfo(flowlog::uint64_t size, BufferUsage bufferUsage,
             MemoryUsage memoryUsage)
      : m_object(flowlog::op(
            [](const ::uint64_t &size, const rhi::BufferUsage &bufferUsage,
               const rhi::MemoryUsage &memoryUsage) -> runtime_type {
              return rhi::BufferInfo{
                  .size = size,
                  .bufferUsage = bufferUsage,
                  .memoryUsage = memoryUsage,
              };
            },
            size, bufferUsage, memoryUsage)) {}

  explicit operator Object<runtime_type>() const noexcept { return m_object; }

private:
  Object<rhi::BufferInfo> m_object;
};

} // namespace strobe::flowlog
