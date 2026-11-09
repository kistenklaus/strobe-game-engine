#pragma once

#include "material.hpp"
#include "strobe/rhi/objects/buffer.hpp"
#include "strobe/rhi/objects/device.hpp"
struct MaterialBuffer {
  static MaterialBuffer create(const strobe::rhi::Device &device,
                               uint16_t materialCount) noexcept {
    MaterialBuffer materials;
    materials.buffer = device.create_buffer({
        .size = materialCount * sizeof(Material),
        .bufferUsage = strobe::rhi::BufferUsage::transfer_dst |
                       strobe::rhi::BufferUsage::storage |
                       strobe::rhi::BufferUsage::uniform,
    });
    materials.materialCapacity = materialCount;

    return materials;
  }
  uint16_t materialCapacity;
  strobe::rhi::Buffer buffer;
};
