#pragma once

#include <cstdint>

namespace strobe::flowlog::intrinsics {

enum PipelineStage : std::uint64_t {
  no_stage = 0,
  indirect_command = 1ull << 0,
  index_input = 1ull << 1,
  vertex_attribute_input = 1ull << 2,
  vertex_shader = 1ull << 3,
  task_shader = 1ull << 4,
  mesh_shader = 1ull << 5,
  fragment_shader = 1ull << 6,
  compute_shader = 1ull << 7,
  ray_tracing_shader = 1ull << 8,
  early_fragment_tests = 1ull << 9,
  late_fragment_tests = 1ull << 10,
  color_attachment_output = 1ull << 11,
  transfer = 1ull << 12,
  host = 1ull << 13,
  all_graphics = 1ull << 14,
  all_commands = 1ull << 15,
};

enum Access : std::uint64_t {
  no_access = 0,
  indirect_command_read = 1ull << 0,
  index_read = 1ull << 1,
  vertex_attribute_read = 1ull << 2,
  uniform_read = 1ull << 3,
  shader_sampled_read = 1ull << 4,
  shader_storage_read = 1ull << 5,
  shader_storage_write = 1ull << 6,
  color_attachment_read = 1ull << 7,
  color_attachment_write = 1ull << 8,
  depth_stencil_attachment_read = 1ull << 9,
  depth_stencil_attachment_write = 1ull << 10,
  transfer_read = 1ull << 11,
  transfer_write = 1ull << 12,
  host_read = 1ull << 13,
  host_write = 1ull << 14,
  memory_read = 1ull << 15,
  memory_write = 1ull << 16,
};

} // namespace strobe::flowlog::intrinsics
