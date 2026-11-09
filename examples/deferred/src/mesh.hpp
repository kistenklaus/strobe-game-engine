#pragma once

#include "vertex.hpp"
#include "strobe/core/containers/vector.hpp"
#include <cstdint>
#include <vector>

struct Mesh {
  uint32_t materialId;
  strobe::Vector<Vertex> verticies;
  strobe::Vector<uint32_t> indicies;
};
