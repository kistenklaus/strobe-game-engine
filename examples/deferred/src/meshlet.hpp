#pragma once

#include <cstdint>

struct Meshlet {
  static constexpr uint32_t MAX_VERTICIES = 128;
  static constexpr uint32_t MAX_TRIANGLES = 128;

  uint32_t vertexOffset;
  uint32_t indexOffset;
  uint8_t vertexCount;
  uint8_t triangleCount;
  uint16_t materialId;
  uint32_t instanceId;
};
