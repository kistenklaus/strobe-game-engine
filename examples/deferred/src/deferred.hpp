#pragma once

#include "geometry_pass.hpp"
#include "hdr.hpp"
#include "imgui.h"
#include "index_buffer.hpp"
#include "light_pass.hpp"
#include "material_buffer.hpp"
#include "mbuffer.hpp"
#include "meshlet_buffer.hpp"
#include "radiance_buffer.hpp"
#include "scene.hpp"
#include "strobe/core/containers/boxed_array.hpp"
#include "strobe/imgui/renderer.hpp"
#include "strobe/rhi/objects/command_buffer.hpp"
#include "strobe/rhi/objects/device.hpp"
#include "taa_pass.hpp"
#include "target.hpp"
#include "tone_mapping_pass.hpp"
#include "vbuffer.hpp"
#include "vertex_buffer.hpp"
#include <cstdint>

struct DeferredRenderer {
private:
  struct Frame {
    strobe::uvec2 gbuffer_extent;

    MaterialBuffer materials;
    VertexBuffer verticies;
    IndexBuffer indicies;

    MeshletBuffer meshlets;

    VBuffer vbuffer{};
    MBuffer mbuffer{};
    RBuffer rbuffer{};
    HDR hdr{};

    void resize(const strobe::rhi::Device &device, strobe::uvec2 target_extent,
                uint32_t materialCount, uint32_t vertexCount,
                uint32_t indexCount, uint32_t meshletCount) noexcept {
      if (target_extent != gbuffer_extent) {
        vbuffer = VBuffer::create(device, target_extent);
        mbuffer = MBuffer::create(device, target_extent);
        rbuffer = RBuffer::create(device, target_extent);
        hdr = HDR::create(device, target_extent);
        gbuffer_extent = target_extent;
      }
      if (materialCount > materials.materialCapacity) {
        materials = MaterialBuffer::create(device, materialCount);
      }
      if (vertexCount > verticies.vertexCapacity) {
        verticies = VertexBuffer::create(device, vertexCount);
      }
      if (indexCount > indicies.indexCapacity) {
        indicies = IndexBuffer::create(device, indexCount);
      }
      if (meshletCount > meshlets.meshletCapacity) {
        meshlets = MeshletBuffer::create(device, meshletCount);
      }
    }

    Frame() noexcept : gbuffer_extent{0, 0} {}
  };

public:
  explicit DeferredRenderer(strobe::rhi::Device device,
                            uint32_t framesInFlight) noexcept
      : m_device(std::move(device)), m_frames(framesInFlight),
        m_geometryPass(m_device), m_lightPass(m_device), m_taaPass(m_device),
        m_toneMappingPass(m_device) {}

  void render(strobe::rhi::CommandBuffer &cmd, const Target &target,
              uint32_t frameIndex, strobe::imgui::Renderer *imgui,
              const Scene &scene) {

    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4{0.12f, 0.12f, 0.12f, 1.0f});
    ImGui::Begin("Deferred-Renderer");

    ImGui::BeginTabBar("Resources");

    auto &frame = m_frames[frameIndex];

    // TODO: Figure this out somehow.
    // just do it on the host.
    uint32_t vertexCount = 1;
    uint32_t indexCount = 1;
    uint32_t meshletCount = 1;

    frame.resize(m_device, target.extent(), scene.materials().size(),
                 vertexCount, indexCount, meshletCount);

    // upload vertex, index, and meshlet buffers.

    cmd.transition_image(frame.vbuffer.depth,
                         strobe::rhi::ImageLayout::undefined,
                         strobe::rhi::ImageLayout::attachment);
    cmd.transition_image(frame.vbuffer.visibility,
                         strobe::rhi::ImageLayout::undefined,
                         strobe::rhi::ImageLayout::attachment);

    m_geometryPass.render(cmd, frame.vbuffer);

    if (ImGui::BeginTabItem("vbuffer")) {

      if (ImGui::TreeNode("visibility")) {
        auto visibility = imgui->snapshot_image(
            cmd, {
                     .image = frame.vbuffer.visibility,
                     .layout = strobe::rhi::ImageLayout::attachment,
                     .subresource = {.aspect = strobe::rhi::ImageAspect::color},
                 });
        auto extent = frame.vbuffer.visibility.extent().xy();
        float width = 600;
        float height = width / float(extent.y()) / float(extent.x());

        ImGui::Image(visibility, ImVec2{width, height});

        ImGui::TreePop();
      }
      if (ImGui::TreeNode("depth")) {
        auto visibility = imgui->snapshot_image(
            cmd, {
                     .image = frame.vbuffer.depth,
                     .layout = strobe::rhi::ImageLayout::attachment,
                     .subresource = {.aspect = strobe::rhi::ImageAspect::depth},
                 });
        auto extent = frame.vbuffer.visibility.extent().xy();
        float width = 600;
        float height = width * float(extent.y()) / float(extent.x());

        ImGui::Image(visibility, ImVec2{width, height});

        ImGui::TreePop();
      }

      ImGui::EndTabItem();
    }

    cmd.transition_image(frame.rbuffer.radiance,
                         strobe::rhi::ImageLayout::undefined,
                         strobe::rhi::ImageLayout::attachment);
    cmd.transition_image(frame.vbuffer.depth,
                         strobe::rhi::ImageLayout::attachment,
                         strobe::rhi::ImageLayout::read_only);
    cmd.transition_image(frame.vbuffer.visibility,
                         strobe::rhi::ImageLayout::attachment,
                         strobe::rhi::ImageLayout::general);

    m_lightPass.render(cmd, frame.vbuffer, frame.rbuffer);

    if (ImGui::BeginTabItem("rbuffer")) {
      if (ImGui::TreeNode("radiance")) {
        auto snapshot = imgui->snapshot_image(
            cmd, {
                     .image = frame.rbuffer.radiance,
                     .layout = strobe::rhi::ImageLayout::attachment,
                     .subresource = {.aspect = strobe::rhi::ImageAspect::color},
                 });
        auto extent = frame.vbuffer.visibility.extent().xy();
        float width = 600;
        float height = width * float(extent.y()) / float(extent.x());

        ImGui::Image(snapshot, ImVec2{width, height});

        ImGui::TreePop();
      }
      ImGui::EndTabItem();
    }

    cmd.transition_image(frame.rbuffer.radiance,
                         strobe::rhi::ImageLayout::undefined,
                         strobe::rhi::ImageLayout::general);

    cmd.transition_image(frame.hdr.color, strobe::rhi::ImageLayout::undefined,
                         strobe::rhi::ImageLayout::general);

    m_taaPass.dispatch(cmd, frame.rbuffer, frame.hdr);

    if (ImGui::BeginTabItem("hdr")) {
      if (ImGui::TreeNode("color")) {
        auto snapshot = imgui->snapshot_image(
            cmd, {
                     .image = frame.hdr.color,
                     .layout = strobe::rhi::ImageLayout::general,
                     .subresource = {.aspect = strobe::rhi::ImageAspect::color},
                 });
        auto extent = frame.vbuffer.visibility.extent().xy();
        float width = 600;
        float height = width * float(extent.y()) / float(extent.x());

        ImGui::Image(snapshot, ImVec2{width, height});

        ImGui::TreePop();
      }
      ImGui::EndTabItem();
    }

    cmd.transition_image(target.color, strobe::rhi::ImageLayout::undefined,
                         strobe::rhi::ImageLayout::general);

    m_toneMappingPass.dispatch(cmd, target, frame.hdr);

    if (ImGui::BeginTabItem("target")) {
      if (ImGui::TreeNode("color")) {
        auto snapshot = imgui->snapshot_image(
            cmd, {
                     .image = target.color,
                     .layout = strobe::rhi::ImageLayout::general,
                     .subresource = {.aspect = strobe::rhi::ImageAspect::color},
                 });
        auto extent = frame.vbuffer.visibility.extent().xy();
        float width = 600;
        float height = width * float(extent.y()) / float(extent.x());

        ImGui::Image(snapshot, ImVec2{width, height});

        ImGui::TreePop();
      }
      ImGui::EndTabItem();
    }

    cmd.transition_image(target.color, strobe::rhi::ImageLayout::general,
                         strobe::rhi::ImageLayout::present);

    ImGui::EndTabBar();
    ImGui::End();
    ImGui::PopStyleColor();
  }

private:
  strobe::rhi::Device m_device;
  strobe::BoxedArray<Frame> m_frames;

  GeometryPass m_geometryPass;
  LightPass m_lightPass;
  TAAPass m_taaPass;
  ToneMappingPass m_toneMappingPass;
};
