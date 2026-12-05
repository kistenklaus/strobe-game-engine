#pragma once

#include "strobe/flowlog/device/fragment_shader.hpp"
#include "strobe/flowlog/device/vertex_shader.hpp"
#include "strobe/flowlog/intr/intr.hpp"
#include "strobe/flowlog/lang.hpp"
#include "strobe/flowlog/object.hpp"
#include "strobe/rhi/objects/device.hpp"
#include "strobe/rhi/rhi.hpp"

namespace strobe::flowlog {

class Device : public Object<rhi::Device> {
public:
  explicit Device(Object<rhi::DeviceInfo> info = rhi::DeviceInfo{})
      : Object(named_op(
            "rhi::create_device",
            [](const rhi::DeviceInfo &info) -> rhi::Device {
              return rhi::create_device(info);
            },
            info)) {}

  FragmentShader create_fragment_shader(
      Object<rhi::FragmentShaderInfo> info = rhi::FragmentShaderInfo{}) {
    return FragmentShader{flowlog::named_op(
        "rhi::Device::create_fragment_shader",
        [](const rhi::Device &device,
           const rhi::FragmentShaderInfo &info) -> rhi::FragmentShader {
          return device.create_fragment_shader(info);
        },
        *this, info)};
  }

  VertexShader create_vertex_shader(
      Object<rhi::VertexShaderInfo> info = rhi::VertexShaderInfo{}) {
    return VertexShader{flowlog::named_op(
        "rhi::Device::create_vertex_shader",
        [](const rhi::Device &device, const rhi::VertexShaderInfo &info)
            -> rhi::VertexShader { return device.create_vertex_shader(info); },
        *this, info)};
  }

private:
};

} // namespace strobe::flowlog
