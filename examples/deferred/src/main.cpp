

#include "deferred.hpp"
#include "imgui.h"
#include "scene.hpp"
#include "strobe/core/color/color.hpp"
#include "strobe/core/lina/vec.hpp"
#include "strobe/imgui/platform.hpp"
#include "strobe/imgui/renderer.hpp"
#include "strobe/rhi/objects/device.hpp"
#include "strobe/rhi/objects/swapchain_image.hpp"
#include "strobe/rhi/rhi.hpp"
#include "window.hpp"
#include <fmt/ostream.h>
#include <tracy/Tracy.hpp>

int main() {
  Window window{{
      .size = strobe::uvec2{800, 600},
      .title = "FLOATING",
  }};

  strobe::rhi::Device device = strobe::rhi::create_device({
      .debug_utils = true,
  });

  strobe::rhi::Queue queue = device.get_queue();
  strobe::rhi::CommandPool cmdpool = device.create_cmdpool();

  strobe::rhi::Swapchain swapchain = device.create_swapchain({
      .window = window.native(),
      .vsync = false,
      .imageUsage = strobe::rhi::ImageUsage::storage |
                    strobe::rhi::ImageUsage::color_attachment |
                    strobe::rhi::ImageUsage::transfer_src,
      .srgb = false,
  });

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  {
    auto &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.ConfigFlags |= ImGuiConfigFlags_ViewportsEnable;

    ImFont *regular = io.Fonts->AddFontFromFileTTF(
        "./third_party/fonts/jetbrains/JetBrainsMonoNL-Light.ttf", 16.0f);
    assert(regular);
    io.FontDefault = regular;
  }

  static constexpr size_t FramesInFlight = 2;

  strobe::imgui::Platform imguiPlatform{window.platform()};
  strobe::imgui::Renderer imguiRenderer{device, FramesInFlight};

  window.show();

  std::array<strobe::rhi::Timepoint, FramesInFlight> fences;
  DeferredRenderer deferred{device, fences.size()};

  Scene scene;

  uint32_t frameIndex = 0;
  while (!window.should_close()) {

    scene.update();
    fences[frameIndex].wait();

    imguiPlatform.new_frame();

    ImGui::DockSpaceOverViewport(0, ImGui::GetMainViewport(),
                                 ImGuiDockNodeFlags_None);

    strobe::rhi::SwapchainImage target = swapchain.acquire();


    strobe::rhi::CommandBuffer cmd = cmdpool.alloc();
    cmd.begin();
    deferred.render(
        cmd,
        {
            .color = target.image(),
            .colorStorageDescriptor = target.storage_image_descriptor(),
        },
        frameIndex, &imguiRenderer, scene);

    ImGui::Render();
    auto *drawData = ImGui::GetDrawData();
    ImGui::UpdatePlatformWindows();
    imguiRenderer.render(cmd, drawData, target.view(),
                         strobe::rhi::ImageLayout::present,
                         strobe::rhi::ImageLayout::present);

    cmd.end();

    queue.wait(target);
    fences[frameIndex] = queue.submit(&cmd);
    queue.present(std::move(target));

    frameIndex = frameIndex + 1;
    if (frameIndex == fences.size()) {
      frameIndex = 0;
    }
    FrameMark;
  }
}
