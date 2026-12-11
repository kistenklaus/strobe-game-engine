#pragma once

#include "strobe/flowlog/frontend/intrinsics/rhi.hpp"
#include "strobe/rhi/types/descriptor_type.hpp"
#include <cassert>

namespace strobe::flowlog::detail {

class DescriptorRecord {
public:
  static constexpr DescriptorRecord
  StorageDescriptorRecord(intrinsics::buffer buffer) noexcept {
    return DescriptorRecord{buffer};
  }

  constexpr rhi::DescriptorType type() const noexcept { return m_type; }

  constexpr intrinsics::buffer buffer() const noexcept {
    assert(m_type == rhi::DescriptorType::storage_buffer);
    return m_buffer;
  }

private:
  explicit constexpr DescriptorRecord(
      intrinsics::buffer buffer) noexcept
      : m_type(rhi::DescriptorType::storage_buffer), m_buffer(buffer) {}

  rhi::DescriptorType m_type;
  union {
    intrinsics::buffer m_buffer;
  };
};

} // namespace strobe::flowlog::detail
