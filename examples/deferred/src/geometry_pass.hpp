#pragma once

#include "geometry.frag.slang.spv.hpp"
#include "geometry.vert.slang.spv.hpp"
#include "strobe/rhi/objects/device.hpp"
#include "strobe/rhi/objects/fragment_shader.hpp"
#include "strobe/rhi/objects/vertex_shader.hpp"
#include "strobe/rhi/types/shader_stage.hpp"
#include "vbuffer.hpp"
#include <limits>

class GeometryPass {
public:
  GeometryPass(const strobe::rhi::Device &device) noexcept
      : m_vertexShader(device.create_vertex_shader({
            .spirv = geometry_vert_slang_spv,
            .nextStage = strobe::rhi::ShaderStage::fragment,
        })),
        m_fragmentShader(device.create_fragment_shader({
            .spirv = geometry_frag_slang_spv,
        })) {}

  void render(strobe::rhi::CommandBuffer &cmd, const VBuffer &vbuffer) {

    static constexpr uint32_t miss_sential =
        std::numeric_limits<uint32_t>::max();
    strobe::rhi::Attachment visibilityAtt = {
        .view = vbuffer.visibilityView,
        .layout = strobe::rhi::ImageLayout::attachment,
        .loadOp = strobe::rhi::AttachmentLoadOp::clear,
        .clearValue = {
            .unsigned4 = strobe::uvec4{miss_sential, miss_sential, miss_sential,
                                       miss_sential},
        }};

    strobe::rhi::Attachment depthAtt{
        .view = vbuffer.depthView,
        .layout = strobe::rhi::ImageLayout::attachment,
        .loadOp = strobe::rhi::AttachmentLoadOp::clear,
    };

    cmd.begin_rendering({
        .colorAttachments = &visibilityAtt,
        .depthAttachment = depthAtt,
    });

    cmd.bind_shader(m_vertexShader);
    cmd.bind_shader(m_fragmentShader);


    cmd.end_rendering();
  }

private:
  strobe::rhi::VertexShader m_vertexShader;
  strobe::rhi::FragmentShader m_fragmentShader;
};
