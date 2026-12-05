#pragma once

#include "strobe/flowlog/object.hpp"
#include "strobe/rhi/objects/vertex_shader.hpp"

namespace strobe::flowlog {

class VertexShader : public Object<rhi::VertexShader> {
public:
  friend class Device;

private:
  explicit VertexShader(Object<rhi::VertexShader> obj) noexcept : Object(obj) {}
};

} // namespace strobe::flowlog
