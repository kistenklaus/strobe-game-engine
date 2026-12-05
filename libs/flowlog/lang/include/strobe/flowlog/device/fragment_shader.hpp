#pragma once
#include "strobe/flowlog/object.hpp"
#include "strobe/rhi/objects/fragment_shader.hpp"

namespace strobe::flowlog {

class FragmentShader : public Object<rhi::FragmentShader> {
public:
  friend class Device;

private:
  explicit FragmentShader(Object<rhi::FragmentShader> obj) noexcept : Object(obj) {}

};
} // namespace strobe::flowlog
