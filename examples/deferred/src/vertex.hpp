#pragma once

#include "strobe/core/lina/vec.hpp"

struct Vertex {
  strobe::vec3 position;
  strobe::vec3 normal;
  strobe::uvec2 uv;
};
