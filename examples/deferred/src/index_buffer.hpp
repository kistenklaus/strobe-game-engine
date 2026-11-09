#pragma once

#include "strobe/rhi/objects/buffer.hpp"
#include "strobe/rhi/objects/device.hpp"
#include "strobe/rhi/types/buffer_usage.hpp"

struct IndexBuffer {

  static IndexBuffer create(const strobe::rhi::Device &device,
                            uint32_t indexCount) {
    IndexBuffer ibo;

    ibo.buffer = device.create_buffer({
        .size = sizeof(uint8_t) * indexCount,
        .bufferUsage = strobe::rhi::BufferUsage::index |
                       strobe::rhi::BufferUsage::transfer_dst |
                       strobe::rhi::BufferUsage::storage,
    });
    ibo.indexCapacity = indexCount;
    return ibo;
  }

  uint32_t indexCapacity;
  strobe::rhi::Buffer buffer;
};
