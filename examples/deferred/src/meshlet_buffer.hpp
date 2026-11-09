#pragma once

#include "meshlet.hpp"
#include "strobe/rhi/objects/buffer.hpp"
#include "strobe/rhi/objects/device.hpp"
#include "strobe/rhi/types/buffer_usage.hpp"
struct MeshletBuffer {

  static MeshletBuffer create(const strobe::rhi::Device &device,
                              uint32_t meshletCount) {
    MeshletBuffer meshlets;
    meshlets.buffer = device.create_buffer({
        .size = sizeof(Meshlet) * meshletCount,
        .bufferUsage = strobe::rhi::BufferUsage::transfer_dst |
                       strobe::rhi::BufferUsage::storage,
    });
    meshlets.meshletCapacity = meshletCount;
    return meshlets;
  }

  uint32_t meshletCapacity;
  strobe::rhi::Buffer buffer;
};
