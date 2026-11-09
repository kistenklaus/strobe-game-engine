#pragma once

#include "strobe/rhi/objects/buffer.hpp"
#include "strobe/rhi/objects/device.hpp"
#include "vertex.hpp"
#include <cstddef>

struct VertexBuffer {

  static VertexBuffer create(const strobe::rhi::Device &device,
                             size_t vertexCount) {

    VertexBuffer vbo;
    vbo.buffer = device.create_buffer({
        .size = sizeof(Vertex) * vertexCount,
        .bufferUsage = strobe::rhi::BufferUsage::transfer_dst |
                       strobe::rhi::BufferUsage::storage |
                       strobe::rhi::BufferUsage::vertex,
    });
    vbo.vertexCapacity = vertexCount;
    return vbo;
  }

  uint32_t vertexCapacity;
  strobe::rhi::Buffer buffer;
};
