#pragma once

#include "strobe/flowlog/flowlog.hpp"
#include "strobe/rhi/objects/compute_shader.hpp"

namespace strobe::flowlog {

class ComputeShader {
public:
  friend class Device;
  using runtime_type = rhi::ComputeShader;
  static ComputeShader external(std::string_view name) noexcept {
    auto external = flowlog::external<const rhi::ComputeShader *>(name);
    auto object = flowlog::static_op(
        [](const rhi::ComputeShader *&external) { return *external; },
        external);
    return ComputeShader{object};
  }

  explicit operator Object<runtime_type>() const noexcept { return m_object; }

private:
  explicit ComputeShader(Object<rhi::ComputeShader> object) noexcept
      : m_object(object) {}

  Object<rhi::ComputeShader> m_object;
};

} // namespace strobe::flowlog
