#include "strobe/rhi/objects/command_buffer.hpp"
#include "strobe/core/containers/small_vector.hpp"
#include "strobe/core/memory/allocator_ref.hpp"
#include "strobe/core/memory/small_monotonic_resource.hpp"
#include "strobe/rhi/buf/buffer_impl.hpp"
#include "strobe/rhi/bvh/bvh_impl.hpp"
#include "strobe/rhi/bvh/scratch_buffer_impl.hpp"
#include "strobe/rhi/cmd/command_buffer_impl.hpp"
#include "strobe/rhi/cmd/command_buffer_rendering_state.hpp"
#include "strobe/rhi/handle.hpp"
#include "strobe/rhi/heap/resource_descriptor_array_impl.hpp"
#include "strobe/rhi/heap/resource_descriptor_impl.hpp"
#include "strobe/rhi/heap/sampler_descriptor_array_impl.hpp"
#include "strobe/rhi/heap/sampler_descriptor_impl.hpp"
#include "strobe/rhi/img/image_view_impl.hpp"
#include "strobe/rhi/memory/memory_allocation_impl.hpp"
#include "strobe/rhi/shader/shader_object_impl.hpp"
#include "strobe/rhi/types/image_aspect.hpp"
#include "strobe/rhi/types/image_subresource_range.hpp"
#include "strobe/rhi/types/tlas_instance.hpp"
#include "strobe/rhi/utils/access_utils.hpp"
#include "strobe/rhi/utils/attachment_load_op_utils.hpp"
#include "strobe/rhi/utils/attachment_store_op_utils.hpp"
#include "strobe/rhi/utils/clear_value_utils.hpp"
#include "strobe/rhi/utils/format_utilts.hpp"
#include "strobe/rhi/utils/image_aspect_utils.hpp"
#include "strobe/rhi/utils/image_layout_utils.hpp"
#include "strobe/rhi/utils/pipeline_stage_utils.hpp"
#include "strobe/rhi/utils/resolve_mode_utils.hpp"
#include "strobe/rhi/vulkan/cmd/barrier.hpp"
#include "strobe/rhi/vulkan/cmd/dispatch.hpp"
#include "strobe/rhi/vulkan/cmd/rendering.hpp"
#include "strobe/rhi/vulkan/cmd/transfer.hpp"
#include "strobe/rhi/vulkan/command_buffer.hpp"
#include "strobe/rhi/vulkan/context/pnf.hpp"
#include <algorithm>
#include <fmt/format.h>
#include <limits>
#include <tracy/Tracy.hpp>
#include <tracy/TracyVulkan.hpp>
#include <vulkan/vulkan_core.h>

#ifdef STROBE_RHI_TRACE_DEVICE
#include "strobe/rhi/vulkan/tracy/profiler.hpp"
#endif

namespace strobe::rhi {

#ifdef STROBE_RHI_TRACE_DEVICE
#define CmdZoneScopedN(impl, name)                                             \
  ZoneScopedN(name);                                                           \
  static constexpr tracy::SourceLocationData TracyConcat(                      \
      strobeRhiSourceLocation, TracyLine){                                     \
      name, TracyFunction, TracyFile, static_cast<uint32_t>(TracyLine), 0};    \
  strobe::rhi::profiler::CmdScope TracyConcat(strobeRhiZone, TracyLine){       \
      &(impl) -> m_profilerScope,                                              \
      &TracyConcat(strobeRhiSourceLocation, TracyLine), (impl)->cmd,           \
      ((impl)->flags & strobe::rhi::CommandBufferFlags::reusable) == 0}
#else
#define CmdZoneScopedN(impl, name) ZoneScopedN(name);
#endif

void CommandBuffer::pin(void *handle) noexcept {
  pin_void_handle<CommandBufferImpl>(handle);
}
void CommandBuffer::unpin(void *handle) noexcept {
  unpin_void_handle<CommandBufferImpl>(handle);
}

void CommandBuffer::begin() {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::begin");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  impl->uninitialized = CommandBufferRenderingState::all;
  impl->required = CommandBufferRenderingState::graphics_pipeline_requirements;
  vulkan::begin_command_buffer(impl->cmd);
}

void CommandBuffer::end() {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::end");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::end_command_buffer(impl->cmd);
}

void CommandBuffer::pipeline_barrier(const PipelineBarrier &barrier) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::pipeline_barrier");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  using scratch_alloc = SmallMonotonicResource<scratch_allocator, 1024>;
  using scratch_alloc_ref = AllocatorReference<scratch_alloc>;
  scratch_alloc scratch;

  Vector<VkMemoryBarrier2, scratch_alloc_ref> memoryBarriers(
      barrier.memoryBarriers.size(), &scratch);
  Vector<VkBufferMemoryBarrier2, scratch_alloc_ref> bufferBarriers(
      barrier.bufferBarriers.size(), &scratch);
  Vector<VkImageMemoryBarrier2, scratch_alloc_ref> imageBarriers(
      barrier.imageBarriers.size(), &scratch);

  for (uint32_t i = 0; i < barrier.memoryBarriers.size(); ++i) {
    const auto &bar = barrier.memoryBarriers[i];
    memoryBarriers[i] = VkMemoryBarrier2{
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
        .pNext = nullptr,
        .srcStageMask = to_vk_pipeline_stage(bar.srcStage),
        .srcAccessMask = to_vk_access(bar.srcAccess),
        .dstStageMask = to_vk_pipeline_stage(bar.dstStage),
        .dstAccessMask = to_vk_access(bar.dstAccess),
    };
  }

  for (uint32_t i = 0; i < barrier.bufferBarriers.size(); ++i) {
    const auto &bar = barrier.bufferBarriers[i];
    impl->state.retain(bar.buffer);
    auto *buf_impl = object_handle_ptr<BufferImpl>(bar.buffer);
    buf_impl->commit();
    bufferBarriers[i] = VkBufferMemoryBarrier2{
        .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2,
        .pNext = nullptr,
        .srcStageMask = to_vk_pipeline_stage(bar.srcStage),
        .srcAccessMask = to_vk_access(bar.srcAccess),
        .dstStageMask = to_vk_pipeline_stage(bar.dstStage),
        .dstAccessMask = to_vk_access(bar.dstAccess),
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .buffer = buf_impl->buffer.handle,
        .offset = 0,
        .size = VK_WHOLE_SIZE,
    };
  }

  for (uint32_t i = 0; i < barrier.imageBarriers.size(); ++i) {
    const auto &bar = barrier.imageBarriers[i];
    impl->state.retain(bar.image);
    auto *img_impl = object_handle_ptr<ImageImpl>(bar.image);
    img_impl->commit();

    ImageAspect aspect = bar.subresource.aspect;
    if (aspect == ImageAspect::none) {
      aspect = format_image_aspects(img_impl->format);
    }

    uint32_t levelCount = bar.subresource.levelCount;
    if (levelCount == REMAINING_MIP_LEVELS) {
      assert(bar.subresource.baseMipLevel < img_impl->mip_levels);
      levelCount = img_impl->mip_levels - bar.subresource.baseMipLevel;
    }

    uint32_t layerCount = bar.subresource.layerCount;
    if (layerCount == REMAINING_ARRAY_LAYERS) {
      assert(bar.subresource.baseArrayLayer < img_impl->arrayLayers);
      layerCount = img_impl->arrayLayers - bar.subresource.baseArrayLayer;
    }

    imageBarriers[i] = VkImageMemoryBarrier2{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .pNext = nullptr,
        .srcStageMask = to_vk_pipeline_stage(bar.srcStage),
        .srcAccessMask = to_vk_access(bar.srcAccess),
        .dstStageMask = to_vk_pipeline_stage(bar.dstStage),
        .dstAccessMask = to_vk_access(bar.dstAccess),
        .oldLayout = to_vk_image_layout(bar.srcLayout),
        .newLayout = to_vk_image_layout(bar.dstLayout),
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = img_impl->image.handle,
        .subresourceRange =
            VkImageSubresourceRange{
                .aspectMask = to_vk_image_aspect(aspect),
                .baseMipLevel = bar.subresource.baseMipLevel,
                .levelCount = levelCount,
                .baseArrayLayer = bar.subresource.baseArrayLayer,
                .layerCount = layerCount,
            },
    };
  }

  vulkan::cmd_pipeline_barrier(impl->cmd, memoryBarriers, bufferBarriers,
                               imageBarriers, 0);
}

void CommandBuffer::memory_barrier(const MemoryBarrier &barrier) {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::memory_barrier");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_memory_barrier(impl->cmd, barrier, 0);
}

void CommandBuffer::memory_barrier(AccessScope src, AccessScope dst) {
  assert(m_handle);
  memory_barrier(MemoryBarrier{
      .srcStage = src.stage,
      .srcAccess = src.access,
      .dstStage = dst.stage,
      .dstAccess = dst.access,
  });
}
void CommandBuffer::transition_image(const Image &image, ImageLayout src,
                                     ImageLayout dst) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::transition_image");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  auto *img_impl = object_handle_ptr<ImageImpl>(image);
  img_impl->commit();
  vulkan::cmd_transition_image(
      impl->cmd, img_impl->image,
      ImageSubresourceRange{
          .aspect = format_image_aspects(image.format()),
          .baseMipLevel = 0,
          .levelCount = image.mip_levels(),
          .baseArrayLayer = 0,
          .layerCount = image.arrayLayers(),
      },
      src, dst);
  impl->state.retain(image);
}

void CommandBuffer::begin_rendering(const RenderingInfo &info) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::begin_rendering");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);

  SmallVector<VkRenderingAttachmentInfo, 4> colorAttachments{
      info.colorAttachments.size()};
  uvec2 minExtent = uvec2(std::numeric_limits<unsigned int>::max());
  for (uint32_t i = 0; i < colorAttachments.size(); ++i) {
    const auto &attachment = info.colorAttachments[i];
    impl->state.retain(attachment.view);
    colorAttachments[i] = VkRenderingAttachmentInfo{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .pNext = nullptr,
        .imageView =
            object_handle_ptr<ImageViewImpl>(attachment.view)->imageView.handle,
        .imageLayout = to_vk_image_layout(attachment.layout),
        .resolveMode = to_vk_resolve_mode(attachment.resolveMode),
        .resolveImageView =
            attachment.resolveView
                ? (object_handle_ptr<ImageViewImpl>(attachment.resolveView)
                       ->imageView.handle)
                : VK_NULL_HANDLE,
        .resolveImageLayout = VK_IMAGE_LAYOUT_GENERAL,
        .loadOp = to_vk_attachment_load_op(attachment.loadOp),
        .storeOp = to_vk_attachment_store_op(attachment.storeOp),
        .clearValue = to_vk_clear_value(attachment.clearValue),
    };
    minExtent.x() = std::min(minExtent.x(), attachment.view.extent().x());
    minExtent.y() = std::min(minExtent.y(), attachment.view.extent().y());
  }

  std::optional<VkRenderingAttachmentInfo> depthAttachment{};
  if (info.depthAttachment.has_value()) {
    const auto &attachment = info.depthAttachment.value();
    impl->state.retain(attachment.view);
    depthAttachment = VkRenderingAttachmentInfo{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .pNext = nullptr,
        .imageView =
            object_handle_ptr<ImageViewImpl>(attachment.view)->imageView.handle,
        .imageLayout = to_vk_image_layout(attachment.layout),
        .resolveMode = to_vk_resolve_mode(attachment.resolveMode),
        .resolveImageView =
            attachment.resolveView
                ? (object_handle_ptr<ImageViewImpl>(attachment.resolveView)
                       ->imageView.handle)
                : VK_NULL_HANDLE,
        .resolveImageLayout = VK_IMAGE_LAYOUT_GENERAL,
        .loadOp = to_vk_attachment_load_op(attachment.loadOp),
        .storeOp = to_vk_attachment_store_op(attachment.storeOp),
        .clearValue = to_vk_clear_value(attachment.clearValue),
    };
    minExtent.x() = std::min(minExtent.x(), attachment.view.extent().x());
    minExtent.y() = std::min(minExtent.y(), attachment.view.extent().y());
  }

  std::optional<VkRenderingAttachmentInfo> stencilAttachment{};
  if (info.stencilAttachment.has_value()) {
    const auto &attachment = info.stencilAttachment.value();
    impl->state.retain(attachment.view);
    stencilAttachment = VkRenderingAttachmentInfo{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .pNext = nullptr,
        .imageView =
            object_handle_ptr<ImageViewImpl>(attachment.view)->imageView.handle,
        .imageLayout = to_vk_image_layout(attachment.layout),
        .resolveMode = to_vk_resolve_mode(attachment.resolveMode),
        .resolveImageView =
            attachment.resolveView
                ? (object_handle_ptr<ImageViewImpl>(attachment.resolveView)
                       ->imageView.handle)
                : VK_NULL_HANDLE,
        .resolveImageLayout = VK_IMAGE_LAYOUT_GENERAL,
        .loadOp = to_vk_attachment_load_op(attachment.loadOp),
        .storeOp = to_vk_attachment_store_op(attachment.storeOp),
        .clearValue = to_vk_clear_value(attachment.clearValue),
    };
    minExtent.x() = std::min(minExtent.x(), attachment.view.extent().x());
    minExtent.y() = std::min(minExtent.y(), attachment.view.extent().y());
  }

  Rect renderArea = info.renderArea;
  if (renderArea.extent == uvec2(0, 0)) {
    renderArea.extent = minExtent;
  }

  vulkan::cmd_begin_rendering(impl->cmd,
                              {
                                  .renderArea = renderArea,
                                  .layerCount = info.layerCount,
                                  .viewMask = info.viewMask,
                                  .colorAttachments = colorAttachments,
                                  .depthAttachment = depthAttachment,
                                  .stencilAttachment = stencilAttachment,
                              });
  impl->renderingColorAttachmentCount = info.colorAttachments.size();
}

void CommandBuffer::end_rendering() noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::end_rendering");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_end_rendering(impl->cmd);
  impl->renderingColorAttachmentCount = std::numeric_limits<uint32_t>::max();
}

void CommandBuffer::set_viewports(span<const Viewport> viewports) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_viewports");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_viewports(impl->cmd, viewports);
}

void CommandBuffer::set_scissors(span<const Rect> scissors) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_scissors");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_scissors(impl->cmd, scissors);
}

void CommandBuffer::set_rasterizer_discard_enable(bool discardEnable) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_rasterizer_discard_enable");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  if (discardEnable) {
    impl->required &=
        ~CommandBufferRenderingState::post_rasterization_requirements;
  } else {
    impl->required |=
        CommandBufferRenderingState::post_rasterization_requirements;
  }
  vulkan::cmd_set_rasterizer_discard_enable(impl->cmd, discardEnable);
  impl->uninitialized &=
      ~CommandBufferRenderingState::rasterizer_discard_enable;
}

void CommandBuffer::set_primitive_topology(
    PrimitiveTopology topology) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_primitive_topology");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_primitive_topology(impl->cmd, topology);
  impl->uninitialized &= ~CommandBufferRenderingState::primitive_topology;
}

void CommandBuffer::set_primitive_restart(bool restartEnable) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_primitive_restart");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_primitive_restart(impl->cmd, restartEnable);
  impl->uninitialized &= ~CommandBufferRenderingState::primitive_restart_enable;
}

void CommandBuffer::set_cull_mode(CullMode cullMode) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_cull_mode");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_cull_mode(impl->cmd, cullMode);
  impl->uninitialized &= ~CommandBufferRenderingState::cull_mode;
}

void CommandBuffer::set_front_face(FrontFace frontFace) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_front_face");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_front_face(impl->cmd, frontFace);
  impl->uninitialized &= ~CommandBufferRenderingState::front_face;
}

void CommandBuffer::set_depth_bias_enable(bool depthBiasEnable) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_depth_bias_enable");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_depth_bias_enable(impl->cmd, depthBiasEnable);
  impl->uninitialized &= ~CommandBufferRenderingState::depth_bias_enable;
}

void CommandBuffer::set_depth_test_enable(bool depthTestEnable) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_depth_test_enable");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  if (depthTestEnable) {
    impl->required |= CommandBufferRenderingState::depth_compare_op;
  } else {
    impl->required &= ~CommandBufferRenderingState::depth_compare_op;
  }
  vulkan::cmd_set_depth_test_enable(impl->cmd, depthTestEnable);
  impl->uninitialized &= ~CommandBufferRenderingState::depth_test_enable;
}

void CommandBuffer::set_depth_write_enable(bool depthWriteEnable) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_depth_write_enable");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_depth_write_enable(impl->cmd, depthWriteEnable);
  impl->uninitialized &= ~CommandBufferRenderingState::depth_write_enable;
}

void CommandBuffer::set_depth_compare_op(CompareOp op) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_depth_compare_op");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_depth_compare_op(impl->cmd, op);
  impl->uninitialized &= ~CommandBufferRenderingState::depth_compare_op;
}

void CommandBuffer::set_depth_bounds_test_enable(
    bool depthBoundsTestEnable) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_depth_bounds_test_enable");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  if (depthBoundsTestEnable) {
    impl->required |= CommandBufferRenderingState::depth_bounds;
  } else {
    impl->required &= ~CommandBufferRenderingState::depth_bounds;
  }
  vulkan::cmd_set_depth_bounds_test_enable(impl->cmd, depthBoundsTestEnable);
  impl->uninitialized &= ~CommandBufferRenderingState::depth_bounds_test_enable;
}

void CommandBuffer::set_depth_bounds(float minDepthBound,
                                     float maxDepthBound) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_depth_bounds");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_depth_bounds(impl->cmd, minDepthBound, maxDepthBound);
  impl->uninitialized &= ~CommandBufferRenderingState::depth_bounds;
}

void CommandBuffer::set_stencil_test_enable(bool stencilTestEnable) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_stencil_test_enable");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_stencil_test_enable(impl->cmd, stencilTestEnable);
  impl->uninitialized &= ~CommandBufferRenderingState::stencil_test_enable;
}

void CommandBuffer::set_stencil_op(StencilFace faceMask, StencilOp failOp,
                                   StencilOp passOp, StencilOp depthFailOp,
                                   CompareOp compareOp) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_stencil_op");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_stencil_op(impl->cmd, faceMask, failOp, passOp, depthFailOp,
                             compareOp);
}

void CommandBuffer::set_stencil_compare_mask(StencilFace faceMask,
                                             uint32_t compareMask) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_stencil_compare_mask");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_stencil_compare_mask(impl->cmd, faceMask, compareMask);
  impl->uninitialized &= ~CommandBufferRenderingState::stencil_compare_mask;
}

void CommandBuffer::set_stencil_write_mask(StencilFace faceMask,
                                           uint32_t writeMask) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_stencil_write_mask");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_stencil_write_mask(impl->cmd, faceMask, writeMask);
}

void CommandBuffer::set_stencil_reference(StencilFace faceMask,
                                          uint32_t reference) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_stencil_reference");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_stencil_reference(impl->cmd, faceMask, reference);
}

void CommandBuffer::set_blend_constants(vec4 constants) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_blend_constants");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_blend_constants(impl->cmd, constants);
}

void CommandBuffer::set_line_width(float lineWidth) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_line_width");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_line_width(impl->cmd, lineWidth);
}

void CommandBuffer::set_depth_bias(float depthBiasConstantFactor,
                                   float depthBiasClamp,
                                   float depthBiasSlope) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_depth_bias");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_depth_bias(impl->cmd, depthBiasConstantFactor, depthBiasClamp,
                             depthBiasSlope);
}

void CommandBuffer::set_vertex_input(
    span<const VertexBinding> bindings,
    span<const VertexAttribute> attributes) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_vertex_input");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_vertex_input(impl->ctx, impl->cmd, bindings, attributes);
  impl->uninitialized &= ~CommandBufferRenderingState::vertex_input;
}

void CommandBuffer::set_rasterization_samples(
    SampleCount rasterizationSamples) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_rasterization_samples");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  impl->required |= CommandBufferRenderingState::sample_mask;
  vulkan::cmd_set_rasterizer_samples(impl->ctx, impl->cmd,
                                     rasterizationSamples);
  impl->uninitialized &= ~CommandBufferRenderingState::rasterization_samples;
}

void CommandBuffer::set_sample_mask(SampleCount samples,
                                    uint64_t mask) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_sample_mask");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  impl->required |= CommandBufferRenderingState::rasterization_samples;
  vulkan::cmd_set_sample_mask(impl->ctx, impl->cmd, samples, mask);
  impl->uninitialized &= ~CommandBufferRenderingState::sample_mask;
}

void CommandBuffer::set_alpha_to_coverage_enable(
    bool alphaToCoverageEnable) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_alpha_to_coverage_enable");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_alpha_to_coverage_enable(impl->ctx, impl->cmd,
                                           alphaToCoverageEnable);
  impl->uninitialized &= ~CommandBufferRenderingState::alpha_to_coverage_enable;
}

void CommandBuffer::set_polygon_mode(PolygonMode polygonMode) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_polygon_mode");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_polygon_mode(impl->ctx, impl->cmd, polygonMode);
  impl->uninitialized &= ~CommandBufferRenderingState::polygon_mode;
}

void CommandBuffer::set_depth_clamp_enable(bool depthClampEnable) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_depth_clamp_enable");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_depth_clamp_enable(impl->ctx, impl->cmd, depthClampEnable);
  impl->uninitialized &= ~CommandBufferRenderingState::depth_clamp_enable;
}

void CommandBuffer::set_logic_op_enable(bool logicOpEnable) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_logic_op_enable");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_logic_op_enable(impl->ctx, impl->cmd, logicOpEnable);
  impl->uninitialized &= ~CommandBufferRenderingState::logic_op_enable;
}

void CommandBuffer::set_logic_op(LogicOp logicOp) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_logic_op");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_logic_op(impl->ctx, impl->cmd, logicOp);
}

void CommandBuffer::set_color_blend_enable(uint32_t firstAttachment,
                                           uint32_t attachmentCount,
                                           uint32_t bitmask) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_color_blend_enable");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_color_blend_enable(impl->ctx, impl->cmd, firstAttachment,
                                     attachmentCount, bitmask);
  impl->uninitialized &= ~CommandBufferRenderingState::color_blend_enable;
}

void CommandBuffer::set_color_blend_equation(
    uint32_t firstAttachment,
    span<const BlendEquation> colorBlendEquations) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_color_blend_equation");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_color_blend_equation(impl->ctx, impl->cmd, firstAttachment,
                                       colorBlendEquations);
}

void CommandBuffer::set_color_write_mask(
    uint32_t firstAttachment,
    span<const ColorComponent> colorWriteMasks) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_color_write_mask");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_color_write_mask(impl->ctx, impl->cmd, firstAttachment,
                                   colorWriteMasks);
  impl->uninitialized &= ~CommandBufferRenderingState::color_write_mask;
}

void CommandBuffer::set_alpha_to_one_enable(bool alphaToOneEnable) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_alpha_to_one_enable");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_alpha_to_one_enable(impl->ctx, impl->cmd, alphaToOneEnable);
  impl->uninitialized &= ~CommandBufferRenderingState::alpha_to_one_enable;
}

void CommandBuffer::set_patch_control_points(
    uint32_t patchControlPoints) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::set_patch_control_points");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  vulkan::cmd_set_patch_control_points(impl->ctx, impl->cmd,
                                       patchControlPoints);
}

void CommandBuffer::bind_shader(const VertexShader &shader) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::bind_shader(VertexShader)");
  assert(shader);
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  impl->required |= CommandBufferRenderingState::vertex_shader_requirements;
  vulkan::cmd_bind_shader(impl->ctx, impl->cmd,
                          object_handle_ptr<ShaderObjectImpl>(shader)->shader,
                          VK_SHADER_STAGE_VERTEX_BIT);
  impl->state.retain(shader);
}

void CommandBuffer::bind_shader(const FragmentShader &shader) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::bind_shader(FragmentShader)");
  assert(shader);
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  impl->required |= CommandBufferRenderingState::fragment_shader_requirements;
  vulkan::cmd_bind_shader(impl->ctx, impl->cmd,
                          object_handle_ptr<ShaderObjectImpl>(shader)->shader,
                          VK_SHADER_STAGE_FRAGMENT_BIT);
  impl->state.retain(shader);
}

void CommandBuffer::bind_shader(const ComputeShader &shader) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::bind_shader(ComputeShader)");
  assert(shader);
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  impl->required |= CommandBufferRenderingState::fragment_shader_requirements;
  vulkan::cmd_bind_shader(impl->ctx, impl->cmd,
                          object_handle_ptr<ShaderObjectImpl>(shader)->shader,
                          VK_SHADER_STAGE_COMPUTE_BIT);
  impl->state.retain(shader);
}

void CommandBuffer::unbind_shaders(ShaderStage stages) noexcept {
  assert(m_handle);
  ZoneScopedN("CommandBuffer::unbind_shaders");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  CommandBufferRenderingState unrequired = CommandBufferRenderingState::none;
  if ((stages & ShaderStage::vertex) != 0) {
    unrequired |= CommandBufferRenderingState::vertex_shader_requirements;
  }
  if ((stages & ShaderStage::fragment) != 0) {
    unrequired |= CommandBufferRenderingState::fragment_shader_requirements;
  }
  impl->required &= ~unrequired;
  vulkan::cmd_unbind_shaders(impl->ctx, impl->cmd, stages);
}

void CommandBuffer::bind_vertex_buffers(span<const BufferOffset> bindings,
                                        uint32_t firstBinding) noexcept {
  assert(m_handle);
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  ZoneScopedN("CommandBuffer::bind_vertex_buffers");
  SmallVector<VkBuffer, 8> buffers{bindings.size()};
  SmallVector<VkDeviceSize, 8> offsets(bindings.size());
  for (uint32_t i = 0; i < bindings.size(); ++i) {
    auto *buf_impl = object_handle_ptr<BufferImpl>(bindings[i].buffer);
    buf_impl->commit();
    buffers[i] = buf_impl->buffer.handle;
    offsets[i] = bindings[i].offset;
    impl->state.retain(bindings[i].buffer);
  }
  {
#ifdef STROBE_RHI_TRACE_VK
    ZoneScopedN("vkCmdBindVertexBuffers");
#endif
    vkCmdBindVertexBuffers(impl->cmd.handle, firstBinding, bindings.size(),
                           buffers.data(), offsets.data());
  }
}

void CommandBuffer::bind_index_buffer(const Buffer &buffer, IndexType type,
                                      uint64_t offset) noexcept {
  assert(m_handle);
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  ZoneScopedN("CommandBuffer::bind_index_buffer");
  auto *buf_impl = object_handle_ptr<BufferImpl>(buffer);
  buf_impl->commit();
  vulkan::cmd_bind_index_buffer(
      impl->cmd, {.buffer = buf_impl->buffer, .offset = offset}, type);
  impl->state.retain(buffer);
}

void CommandBuffer::copy_buffer(BufferOffset dst, BufferOffset src,
                                uint64_t size) noexcept {
  assert(m_handle);
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  CmdZoneScopedN(impl, "CommandBuffer::copy(Buffer)");
  auto *dst_impl = object_handle_ptr<BufferImpl>(dst.buffer);
  auto *src_impl = object_handle_ptr<BufferImpl>(src.buffer);
  assert(dst_impl->size > dst.offset);
  assert(src_impl->size > src.offset);
  dst_impl->commit();
  src_impl->commit();
  if (size == std::numeric_limits<uint64_t>::max()) {
    size = std::min(dst_impl->size - dst.offset, src_impl->size - src.offset);
  }
  vulkan::cmd_copy_buffer(
      impl->cmd, {.buffer = dst_impl->buffer, .offset = dst.offset},
      {.buffer = src_impl->buffer, .offset = src.offset}, size);
  impl->state.retain(dst.buffer);
  impl->state.retain(src.buffer);
}

void CommandBuffer::copy_buffer_to_image(ImageRange dst,
                                         BufferImageRange src) noexcept {
  assert(m_handle);
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  CmdZoneScopedN(impl, "CommandBuffer::copy_buffer_to_image");
  auto *dst_impl = object_handle_ptr<ImageImpl>(dst.image);
  auto *src_impl = object_handle_ptr<BufferImpl>(src.buffer);
  dst_impl->commit();
  src_impl->commit();
  assert(dst.offset.x() >= 0);
  assert(dst.offset.y() >= 0);
  assert(dst.offset.z() >= 0);

  if (dst.subresource.layerCount == REMAINING_ARRAY_LAYERS) {
    dst.subresource.layerCount =
        dst.image.arrayLayers() - dst.subresource.baseArrayLayer;
  }

  const auto base_extent = dst.image.extent();
  const uint32_t mip = dst.subresource.mipLevel;

  uvec3 mip_extent{
      std::max(base_extent.x() >> mip, 1u),
      std::max(base_extent.y() >> mip, 1u),
      std::max(base_extent.z() >> mip, 1u),
  };
  if (dst.extent.x() == 0) {
    dst.extent.x() = mip_extent.x() - dst.offset.x();
  }
  if (dst.extent.y() == 0) {
    dst.extent.y() = mip_extent.y() - dst.offset.y();
  }
  if (dst.extent.z() == 0) {
    dst.extent.z() = mip_extent.z() - dst.offset.z();
  }

  assert(uint32_t(dst.offset.x()) + dst.extent.x() <= mip_extent.x());
  assert(uint32_t(dst.offset.y()) + dst.extent.y() <= mip_extent.y());
  assert(uint32_t(dst.offset.z()) + dst.extent.z() <= mip_extent.z());

  vulkan::cmd_copy_buffer_to_image(
      impl->cmd, dst_impl->image, dst.layout, dst.subresource, dst.offset,
      dst.extent, {.buffer = src_impl->buffer, .offset = src.offset},
      src.rowLength, src.imageHeight);

  impl->state.retain(src.buffer);
  impl->state.retain(dst.image);
}

void CommandBuffer::copy_image_to_buffer(BufferImageRange dst,
                                         ImageRange src) noexcept {
  assert(m_handle);
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  CmdZoneScopedN(impl, "CommandBuffer::copy_image_to_buffer");
  auto *dst_impl = object_handle_ptr<BufferImpl>(dst.buffer);
  auto *src_impl = object_handle_ptr<ImageImpl>(src.image);
  dst_impl->commit();
  src_impl->commit();
  if (src.subresource.layerCount == REMAINING_ARRAY_LAYERS) {
    src.subresource.layerCount =
        src.image.arrayLayers() - src.subresource.baseArrayLayer;
  }
  assert(src.offset.x() >= 0);
  assert(src.offset.y() >= 0);
  assert(src.offset.z() >= 0);
  const auto image_extent = src.image.extent();
  const uint32_t mip = src.subresource.mipLevel;
  const uvec3 mip_extent{
      std::max(image_extent.x() >> mip, 1u),
      std::max(image_extent.y() >> mip, 1u),
      std::max(image_extent.z() >> mip, 1u),
  };
  if (src.extent.x() == 0) {
    src.extent.x() = mip_extent.x() - src.offset.x();
  }
  if (src.extent.y() == 0) {
    src.extent.y() = mip_extent.y() - src.offset.y();
  }
  if (src.extent.z() == 0) {
    src.extent.z() = mip_extent.z() - src.offset.z();
  }
  assert(uint32_t(src.offset.x()) + src.extent.x() <= mip_extent.x());
  assert(uint32_t(src.offset.y()) + src.extent.y() <= mip_extent.y());
  assert(uint32_t(src.offset.z()) + src.extent.z() <= mip_extent.z());
  vulkan::cmd_copy_image_to_buffer(
      impl->cmd, {.buffer = dst_impl->buffer, .offset = dst.offset},
      src_impl->image, src.layout, src.subresource, src.offset, src.extent,
      dst.rowLength, dst.imageHeight);

  impl->state.retain(src.image);
  impl->state.retain(dst.buffer);
}

void CommandBuffer::copy_image(ImageRange dst, ImageRange src,
                               uvec3 extent) noexcept {
  assert(m_handle);
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  CmdZoneScopedN(impl, "CommandBuffer::copy_image");

  auto *dst_impl = object_handle_ptr<ImageImpl>(dst.image);
  auto *src_impl = object_handle_ptr<ImageImpl>(src.image);

  if (src.subresource.layerCount == REMAINING_ARRAY_LAYERS) {
    src.subresource.layerCount =
        src.image.arrayLayers() - src.subresource.baseArrayLayer;
  }

  if (dst.subresource.layerCount == REMAINING_ARRAY_LAYERS) {
    dst.subresource.layerCount =
        dst.image.arrayLayers() - dst.subresource.baseArrayLayer;
  }

  vulkan::cmd_copy_image(
      impl->cmd,                                                //
      dst_impl->image, dst.layout, dst.subresource, dst.offset, //
      src_impl->image, src.layout, src.subresource, src.offset, //
      extent);                                                  //
  impl->state.retain(dst.image);
  impl->state.retain(src.image);
}

void CommandBuffer::update(BufferOffset dst, const void *src,
                           uint64_t size) noexcept {
  assert(m_handle);
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  CmdZoneScopedN(impl, "CommandBuffer::upload(Buffer)");
  if (size == 0) {
    return;
  }
  assert(src);
  assert(dst.buffer);
  auto *dst_impl = object_handle_ptr<BufferImpl>(dst.buffer);
  dst_impl->commit();
  assert(dst.offset <= dst_impl->size);
  assert(size <= dst_impl->size - dst.offset);

  auto *mem_impl =
      object_handle_ptr<MemoryAllocationImpl>(dst_impl->allocation);
  if (mem_impl->memoryUsage == MemoryUsage::mapped ||
      mem_impl->memoryUsage == MemoryUsage::mapped_write_sequential ||
      mem_impl->memoryUsage == MemoryUsage::mapped_incoherent) {
    std::memcpy(static_cast<std::byte *>(dst.buffer.ptr()) + dst.offset, src,
                size);
    if (mem_impl->memoryUsage == MemoryUsage::mapped_incoherent) {
      mem_impl->flush();
    }
  } else {
    constexpr size_t MAX_CMD_UPDATE = 128;
    if (size <= MAX_CMD_UPDATE) {
      vulkan::cmd_update_buffer(
          impl->cmd, {.buffer = dst_impl->buffer, .offset = dst.offset}, src,
          size);
    } else {
      impl->staged_upload(
          [&](vulkan::CommandBuffer cmd, StageBuffer stage) {
            {
              ZoneScopedN("memcpy");
              std::memcpy(stage.ptr, src, size);
            }
            vulkan::cmd_copy_buffer(
                cmd, {.buffer = dst_impl->buffer, .offset = dst.offset},
                stage.buffer, size);
          },
          size, 1);
    }
    impl->state.retain(dst.buffer);
  }
};

void CommandBuffer::update(ImageRange dst, const void *src, uint32_t rowLength,
                           uint32_t imageHeight) noexcept {
  assert(m_handle);
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  CmdZoneScopedN(impl, "CommandBuffer::update(Image)");
  assert(src);
  assert(dst.image);
  auto *dst_impl = object_handle_ptr<ImageImpl>(dst.image);
  dst_impl->commit();

  if (dst.subresource.layerCount == REMAINING_ARRAY_LAYERS) {
    dst.subresource.layerCount =
        dst.image.arrayLayers() - dst.subresource.baseArrayLayer;
  }
  assert(dst.subresource.layerCount > 0);
  assert(dst.offset.x() >= 0);
  assert(dst.offset.y() >= 0);
  assert(dst.offset.z() >= 0);
  const auto image_extent = dst.image.extent();
  const uint32_t mip = dst.subresource.mipLevel;
  const uvec3 mip_extent{
      std::max(image_extent.x() >> mip, 1u),
      std::max(image_extent.y() >> mip, 1u),
      std::max(image_extent.z() >> mip, 1u),
  };
  if (dst.extent.x() == 0) {
    dst.extent.x() = mip_extent.x() - dst.offset.x();
  }
  if (dst.extent.y() == 0) {
    dst.extent.y() = mip_extent.y() - dst.offset.y();
  }
  if (dst.extent.z() == 0) {
    dst.extent.z() = mip_extent.z() - dst.offset.z();
  }
  assert(uint32_t(dst.offset.x()) + dst.extent.x() <= mip_extent.x());
  assert(uint32_t(dst.offset.y()) + dst.extent.y() <= mip_extent.y());
  assert(uint32_t(dst.offset.z()) + dst.extent.z() <= mip_extent.z());
  assert(rowLength == 0 || rowLength >= dst.extent.x());
  assert(imageHeight == 0 || imageHeight >= dst.extent.y());

  const auto block_extent = format_block_extent(dst.image.format());
  const uint64_t block_size = format_block_size(dst.image.format());
  auto div_ceil = [](uint64_t x, uint64_t y) { return (x + y - 1) / y; };

  const uint32_t effective_row_length =
      rowLength != 0 ? rowLength : dst.extent.x();

  const uint32_t effective_image_height =
      imageHeight != 0 ? imageHeight : dst.extent.y();

  // Explicit Vulkan pitches must respect the format's block dimensions.
  assert(rowLength == 0 || rowLength % block_extent.x() == 0);
  assert(imageHeight == 0 || imageHeight % block_extent.y() == 0);

  const uint64_t row_blocks = div_ceil(effective_row_length, block_extent.x());
  const uint64_t image_rows =
      div_ceil(effective_image_height, block_extent.y());
  const uint64_t copy_blocks_x = div_ceil(dst.extent.x(), block_extent.x());
  const uint64_t copy_blocks_y = div_ceil(dst.extent.y(), block_extent.y());
  const uint64_t copy_blocks_z = div_ceil(dst.extent.z(), block_extent.z());
  const uint64_t row_stride = row_blocks * block_size;
  const uint64_t image_stride = image_rows * row_stride;

  // For array images extent.z == 1; for 3D images layerCount == 1.
  const uint64_t slice_count = copy_blocks_z * dst.subresource.layerCount;
  const uint64_t size = (slice_count - 1) * image_stride +
                        (copy_blocks_y - 1) * row_stride +
                        copy_blocks_x * block_size;

  impl->staged_upload(
      [&](vulkan::CommandBuffer cmd, StageBuffer stage) {
        {
          ZoneScopedN("memcpy");
          std::memcpy(stage.ptr, src, size);
        }

        vulkan::cmd_copy_buffer_to_image(
            cmd, dst_impl->image, dst.layout, dst.subresource, dst.offset,
            dst.extent, stage.buffer, rowLength, imageHeight);
      },
      size, block_size);

  impl->state.retain(dst.image);
}

void CommandBuffer::draw(uint32_t vertexCount, uint32_t instanceCount,
                         uint32_t firstVertex,
                         uint32_t firstInstance) noexcept {
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  CmdZoneScopedN(impl, "CommandBuffer::draw");

  if (auto missing = impl->required & impl->uninitialized; missing != 0) {
    impl->set_default_rendering_state(missing);
  }
  impl->flush_pc();
  vulkan::cmd_draw(impl->cmd, vertexCount, instanceCount, firstVertex,
                   firstInstance);
}

void CommandBuffer::draw_indexed(uint32_t indexCount, uint32_t instanceCount,
                                 uint32_t firstIndex, int32_t vertexOffset,
                                 uint32_t firstInstance) noexcept {
  ZoneScopedN("CommandBuffer::draw_indexed");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  if (auto missing = impl->required & impl->uninitialized; missing != 0) {
    impl->set_default_rendering_state(missing);
  }
  impl->flush_pc();
  vulkan::cmd_draw_indexed(impl->cmd, indexCount, instanceCount, firstIndex,
                           vertexOffset, firstInstance);
}

void CommandBuffer::dispatch(uint32_t groupCountX, uint32_t groupCountY,
                             uint32_t groupCountZ) noexcept {

  ZoneScopedN("CommandBuffer::dispatch");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  impl->flush_pc();
  vulkan::cmd_dispatch(impl->cmd, groupCountX, groupCountY, groupCountZ);
}

void CommandBuffer::build(
    const Blas &blas,
    span<const TriangleGeometryData> triangleGeometries) noexcept {
  assert(m_handle);
  // Kind of a special case because the the construction is partially
  // cached. makes the code a bit more uggly =^(.
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  CmdZoneScopedN(impl, "CommandBuffer::build(Blas, {TriangleGeometryData})");
  impl->state.retain(blas);

  auto *blas_impl = object_handle_ptr<BvhImpl>(blas);
  object_handle_ptr<BufferImpl>(blas_impl->buffer)->commit();
  auto blasLck = blas_impl->lockBuildInfo();
  auto [buildInfo, buildRange] = blas_impl->buildInfo();

  buildInfo->srcAccelerationStructure = VK_NULL_HANDLE;
  buildInfo->dstAccelerationStructure = blas_impl->accelerationStructure.handle;
  assert(buildInfo->geometryCount == triangleGeometries.size());
  auto *geometries =
      const_cast<VkAccelerationStructureGeometryKHR *>(buildInfo->pGeometries);

  for (uint32_t i = 0; i < triangleGeometries.size(); ++i) {
    const auto &triangleGeometry = triangleGeometries[i];
    assert(buildInfo->pGeometries[i].geometryType ==
           VK_GEOMETRY_TYPE_TRIANGLES_KHR);
    auto *position_impl =
        object_handle_ptr<BufferImpl>(triangleGeometry.positions.buffer);
    assert(position_impl->is_bound());
    impl->state.retain(triangleGeometry.positions.buffer);
    geometries[i].geometry.triangles.vertexData.deviceAddress =
        position_impl->address + triangleGeometry.positions.offset;
    geometries[i].geometry.triangles.vertexStride =
        triangleGeometry.positions.stride;
    buildRange[i].primitiveCount = triangleGeometry.triangleCount;
    assert(buildRange[i].primitiveCount <= blas_impl->maxPrimitiveCount(i));
    if (geometries[i].geometry.triangles.indexType != VK_INDEX_TYPE_NONE_KHR) {
      assert(triangleGeometry.indices.has_value());
      impl->state.retain(triangleGeometry.indices->buffer);
      auto *index_impl =
          object_handle_ptr<BufferImpl>(triangleGeometry.indices->buffer);
      assert(index_impl->is_bound());
      geometries[i].geometry.triangles.indexData.deviceAddress =
          index_impl->address + triangleGeometry.indices->offset;
      buildRange[i].firstVertex = triangleGeometry.indices->vertexOffset;
    }
    if (geometries[i].geometry.triangles.transformData.hostAddress != nullptr) {
      assert(triangleGeometry.transform.has_value());
      impl->state.retain(triangleGeometry.transform->buffer);
      auto *transform_impl =
          object_handle_ptr<BufferImpl>(triangleGeometry.transform->buffer);
      assert(transform_impl->is_bound());
      geometries[i].geometry.triangles.transformData.deviceAddress =
          transform_impl->address + triangleGeometry.transform->offset;
    }
  }
  Buffer scratch = blas_impl->scratchBuffer.buffer();
  impl->state.retain(blas_impl->scratchBuffer.buffer());
  buildInfo->scratchData.deviceAddress =
      object_handle_ptr<ScratchBufferImpl>(blas_impl->scratchBuffer)->address();

  vulkan::vk_cmd_build_acceleration_structures(
      impl->ctx->pnf(), impl->cmd.handle, 1, buildInfo, &buildRange);
}

void CommandBuffer::build(
    const Blas &blas, span<const AabbGeometryData> aabbGeometries) noexcept {
  assert(m_handle);
  // Kind of a special case because the the construction is partially
  // cached. makes the code a bit more uggly =^(.
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  CmdZoneScopedN(impl, "CommandBuffer::build(Blas, {AabbGeometryData})");
  impl->state.retain(blas);

  auto *blas_impl = object_handle_ptr<BvhImpl>(blas);
  object_handle_ptr<BufferImpl>(blas_impl->buffer)->commit();
  auto blasLck = blas_impl->lockBuildInfo();
  auto [buildInfo, buildRange] = blas_impl->buildInfo();

  buildInfo->srcAccelerationStructure = VK_NULL_HANDLE;
  buildInfo->dstAccelerationStructure = blas_impl->accelerationStructure.handle;
  assert(buildInfo->geometryCount == aabbGeometries.size());
  auto *geometries =
      const_cast<VkAccelerationStructureGeometryKHR *>(buildInfo->pGeometries);

  for (uint32_t i = 0; i < aabbGeometries.size(); ++i) {
    const auto &aabbGeometry = aabbGeometries[i];
    assert(geometries[i].geometryType == VK_GEOMETRY_TYPE_AABBS_KHR);

    geometries[i].geometry.aabbs.stride = aabbGeometry.stride;
    impl->state.retain(aabbGeometry.buffer);
    auto *buf_impl = object_handle_ptr<BufferImpl>(aabbGeometry.buffer);
    assert(buf_impl->is_bound());
    geometries[i].geometry.aabbs.data.deviceAddress =
        buf_impl->address + aabbGeometry.offset;
    buildRange[i].primitiveCount = aabbGeometry.count;
    assert(buildRange[i].primitiveCount <= blas_impl->maxPrimitiveCount(i));
  }
  Buffer scratch = blas_impl->scratchBuffer.buffer();
  impl->state.retain(blas_impl->scratchBuffer.buffer());
  buildInfo->scratchData.deviceAddress =
      object_handle_ptr<ScratchBufferImpl>(blas_impl->scratchBuffer)->address();

  vulkan::vk_cmd_build_acceleration_structures(
      impl->ctx->pnf(), impl->cmd.handle, 1, buildInfo, &buildRange);
}

void CommandBuffer::build(const Tlas &tlas, BufferOffset instanceBuffer,
                          uint32_t count) noexcept {
  assert(m_handle);
  assert(tlas);
  assert(instanceBuffer.buffer);
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  CmdZoneScopedN(impl, "CommandBuffer::build(Tlas)");
  impl->state.retain(tlas);
  auto *tlas_impl = object_handle_ptr<BvhImpl>(tlas);
  object_handle_ptr<BufferImpl>(tlas_impl->buffer)->commit();
  auto blasLck = tlas_impl->lockBuildInfo();
  auto [buildInfo, buildRange] = tlas_impl->buildInfo();
  buildInfo->srcAccelerationStructure = VK_NULL_HANDLE;
  buildInfo->dstAccelerationStructure = tlas_impl->accelerationStructure.handle;
  assert(buildInfo->geometryCount == 1);
  assert(buildInfo->pGeometries);
  assert(buildRange);
  auto *geometry =
      const_cast<VkAccelerationStructureGeometryKHR *>(buildInfo->pGeometries);
  assert(geometry->geometryType == VK_GEOMETRY_TYPE_INSTANCES_KHR);
  assert(geometry->geometry.instances.arrayOfPointers == VK_FALSE);
  impl->state.retain(instanceBuffer.buffer);
  auto *buf_impl = object_handle_ptr<BufferImpl>(instanceBuffer.buffer);
  assert(buf_impl->is_bound());
  assert(buf_impl->address != 0);
  assert(count <= tlas_impl->maxPrimitiveCount(0));
  static_assert(sizeof(TlasInstance) ==
                sizeof(VkAccelerationStructureInstanceKHR));

  assert(instanceBuffer.offset < buf_impl->size);
  assert(count <=
         (buf_impl->size - instanceBuffer.offset) / sizeof(TlasInstance));

  assert(buf_impl->address <=
         std::numeric_limits<VkDeviceAddress>::max() - instanceBuffer.offset);

  const VkDeviceAddress instanceAddress =
      buf_impl->address + instanceBuffer.offset;

  assert(instanceAddress % 16 == 0);

  geometry->geometry.instances.data = {
      .deviceAddress = instanceAddress,
  };
  buildRange[0].primitiveCount = count;

  Buffer scratch = tlas_impl->scratchBuffer.buffer();
  impl->state.retain(scratch);
  buildInfo->scratchData.deviceAddress =
      object_handle_ptr<ScratchBufferImpl>(tlas_impl->scratchBuffer)->address();

  vulkan::vk_cmd_build_acceleration_structures(
      impl->ctx->pnf(), impl->cmd.handle, 1, buildInfo, &buildRange);
}

void CommandBuffer::push(uint32_t offset, void *data, uint32_t size) noexcept {
  ZoneScopedN("CommandBuffer::push(data)");
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  std::byte *dst = &impl->pushData[offset];
  std::memcpy(dst, data, size);
  impl->pushDirtyBegin = std::min(impl->pushDirtyBegin, offset);
  impl->pushDirtyEnd = std::max(impl->pushDirtyEnd, offset + size);
}

void CommandBuffer::push(uint32_t offset,
                         const ResourceDescriptor &descriptor) noexcept {
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  auto *desc = object_handle_ptr<ResourceDescriptorImpl>(descriptor);
  push(offset, &desc->index, sizeof(uint32_t));
  impl->state.retain(descriptor);
  impl->bind_resource_heap(desc->heap, desc->ready);
  impl->dma_ready &= desc->ready;
}

void CommandBuffer::push(uint32_t offset,
                         const ResourceDescriptorArray &descriptor) noexcept {
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  auto *desc = object_handle_ptr<ResourceDescriptorArrayImpl>(descriptor);
  push(offset, &desc->index, sizeof(uint32_t));
  impl->state.retain(descriptor);
  impl->bind_resource_heap(desc->heap, desc->ready);
  impl->dma_ready &= desc->ready;
}

void CommandBuffer::push(uint32_t offset,
                         const SamplerDescriptor &descriptor) noexcept {
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  auto *desc = object_handle_ptr<SamplerDescriptorImpl>(descriptor);
  push(offset, &desc->index, sizeof(uint32_t));
  impl->state.retain(descriptor);
  impl->bind_sampler_heap(desc->heap, desc->ready);
  impl->dma_ready &= desc->ready;
}

void CommandBuffer::push(uint32_t offset,
                         const SamplerDescriptorArray &descriptor) noexcept {
  auto *impl = void_handle_ptr<CommandBufferImpl>(m_handle);
  auto *desc = object_handle_ptr<SamplerDescriptorArrayImpl>(descriptor);
  push(offset, &desc->index, sizeof(uint32_t));
  impl->state.retain(descriptor);
  impl->bind_sampler_heap(desc->heap, desc->ready);
  impl->dma_ready &= desc->ready;
}

} // namespace strobe::rhi
