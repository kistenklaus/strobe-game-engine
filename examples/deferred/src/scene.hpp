#pragma once

#include "material.hpp"
#include "mesh.hpp"
#include "strobe/core/containers/span.hpp"
#include <initializer_list>

class Scene {
public:
  void update() {

    m_materials.resize(1);
    m_materials[0].albedo = strobe::vec3{0.3f, 0.8f, 0.2f};

    m_meshes.resize(1);
    m_meshes[0].materialId = 0;
    m_meshes[0].verticies.assign(std::initializer_list<Vertex>{
        // Front (+Z)
        {.position = {-0.5f, -0.5f, 0.5f}, .normal = {0, 0, 1}, .uv = {0, 0}},
        {.position = {0.5f, -0.5f, 0.5f}, .normal = {0, 0, 1}, .uv = {1, 0}},
        {.position = {0.5f, 0.5f, 0.5f}, .normal = {0, 0, 1}, .uv = {1, 1}},
        {.position = {-0.5f, 0.5f, 0.5f}, .normal = {0, 0, 1}, .uv = {0, 1}},

        // Back (-Z)
        {.position = {0.5f, -0.5f, -0.5f}, .normal = {0, 0, -1}, .uv = {0, 0}},
        {.position = {-0.5f, -0.5f, -0.5f}, .normal = {0, 0, -1}, .uv = {1, 0}},
        {.position = {-0.5f, 0.5f, -0.5f}, .normal = {0, 0, -1}, .uv = {1, 1}},
        {.position = {0.5f, 0.5f, -0.5f}, .normal = {0, 0, -1}, .uv = {0, 1}},

        // Left (-X)
        {.position = {-0.5f, -0.5f, -0.5f}, .normal = {-1, 0, 0}, .uv = {0, 0}},
        {.position = {-0.5f, -0.5f, 0.5f}, .normal = {-1, 0, 0}, .uv = {1, 0}},
        {.position = {-0.5f, 0.5f, 0.5f}, .normal = {-1, 0, 0}, .uv = {1, 1}},
        {.position = {-0.5f, 0.5f, -0.5f}, .normal = {-1, 0, 0}, .uv = {0, 1}},

        // Right (+X)
        {.position = {0.5f, -0.5f, 0.5f}, .normal = {1, 0, 0}, .uv = {0, 0}},
        {.position = {0.5f, -0.5f, -0.5f}, .normal = {1, 0, 0}, .uv = {1, 0}},
        {.position = {0.5f, 0.5f, -0.5f}, .normal = {1, 0, 0}, .uv = {1, 1}},
        {.position = {0.5f, 0.5f, 0.5f}, .normal = {1, 0, 0}, .uv = {0, 1}},

        // Top (+Y)
        {.position = {-0.5f, 0.5f, 0.5f}, .normal = {0, 1, 0}, .uv = {0, 0}},
        {.position = {0.5f, 0.5f, 0.5f}, .normal = {0, 1, 0}, .uv = {1, 0}},
        {.position = {0.5f, 0.5f, -0.5f}, .normal = {0, 1, 0}, .uv = {1, 1}},
        {.position = {-0.5f, 0.5f, -0.5f}, .normal = {0, 1, 0}, .uv = {0, 1}},

        // Bottom (-Y)
        {.position = {-0.5f, -0.5f, -0.5f}, .normal = {0, -1, 0}, .uv = {0, 0}},
        {.position = {0.5f, -0.5f, -0.5f}, .normal = {0, -1, 0}, .uv = {1, 0}},
        {.position = {0.5f, -0.5f, 0.5f}, .normal = {0, -1, 0}, .uv = {1, 1}},
        {.position = {-0.5f, -0.5f, 0.5f}, .normal = {0, -1, 0}, .uv = {0, 1}},
    });

    m_meshes[0].indicies.assign(std::initializer_list<uint32_t>{
        0,  1,  2,  0,  2,  3,  4,  5,  6,  4,  6,  7,  8,  9,  10, 8,  10, 11,
        12, 13, 14, 12, 14, 15, 16, 17, 18, 16, 18, 19, 20, 21, 22, 20, 22, 23,
    });
  }

  strobe::span<const Material> materials() const noexcept {
    return m_materials;
  }

  strobe::span<const Mesh> meshes() const noexcept { return m_meshes; }

private:
  std::vector<Material> m_materials;
  std::vector<Mesh> m_meshes;
};
