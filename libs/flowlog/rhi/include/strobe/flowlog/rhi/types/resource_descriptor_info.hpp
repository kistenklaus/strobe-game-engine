#pragma once

#include "strobe/flowlog/flowlog.hpp"
#include "strobe/flowlog/lang/inttypes.hpp"
#include "strobe/flowlog/rhi/buffer.hpp"
#include "strobe/rhi/types/resource_descriptor_info.hpp"
#include <limits>

namespace strobe::flowlog {

struct StorageBufferDescriptorInfo {
  Buffer buffer{};
  flowlog::u64 size = std::numeric_limits<::uint64_t>::max();
  flowlog::u64 offset = 0;

  explicit operator Object<rhi::StorageBufferDescriptorInfo>() const noexcept {
    return flowlog::op(
        [](const rhi::Buffer &buffer, const ::uint64_t &size,
           const ::uint64_t &offset) {
          return rhi::StorageBufferDescriptorInfo{
              .buffer = buffer,
              .size = size,
              .offset = offset,
          };
        },
        buffer, size, offset);
  }
};

} // namespace strobe::flowlog
