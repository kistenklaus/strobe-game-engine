#include "cmd_barrier_model.hpp"
#include "cmd_model.hpp"
#include "op_access_model.hpp"
#include "op_barrier_model.hpp"
#include "op_model.hpp"
#include "strobe/flowlog/any.hpp"
#include "strobe/flowlog/entity.hpp"
#include "strobe/flowlog/model.hpp"
#include "swapchain_model.hpp"
#include "task_model.hpp"
#include <chrono>
#include <fmt/format.h>
#include <random>

using namespace strobe;

int main() {
  flowlog::Model model;

  OpModel op{&model};
  OpAccessModel access{&model, op};
  OpBarrierModel barriers{&model, op};
  TaskModel task{&model, op};
  CmdModel cmd{&model, op};
  CmdBarrierModel cmb{&model, op, cmd};
  // SwapchainModel swap{&model, op, cmd};

  // later in lang.
  Task *pending_entry = nullptr;
  Operation *prev_op = nullptr;
  auto emit_op = [&](std::string_view name) -> Operation * {
    auto operation = model.let<Operation>(name);
    if (prev_op != nullptr) {
      op.next(prev_op, operation) |= true;
    }
    if (pending_entry != nullptr) {
      task.task_entry_before(pending_entry, operation) |= true;
      pending_entry = nullptr;
    }
    prev_op = operation;
    return operation;
  };

  auto emit_task_entry = [&](std::string_view name) {
    pending_entry = model.let<Task>(name);
  };

  auto queue = model.let<Queue>("universal-queue");
  auto queue_host = model.let<MemoryLocation>("universal-queue-loc");

  auto mesh_queue = model.let<Queue>("mesh-queue");
  auto mesh_queue_host = model.let<MemoryLocation>("mesh-queue-loc");

  auto target = model.let<Image>("target");
  auto target_host = model.let<MemoryLocation>("target-loc");

  auto vertex_buffer = model.let<Buffer>("vertex-buffer");
  auto vertex_buffer_host = model.let<MemoryLocation>("vertex-buffer-loc");

  auto index_buffer = model.let<Buffer>("index-buffer");
  auto index_buffer_host = model.let<MemoryLocation>("index-buffer-loc");

  auto gfx_cmdbuf = model.let<CommandBuffer>("render-cmdbuf");
  auto gfx_cmdbuf_host = model.let<MemoryLocation>("render-cmdbuf-loc");

  auto swapchain = model.let<Swapchain>("swapchain");
  auto swapchain_host = model.let<MemoryLocation>("swapchain-loc");

  {
    emit_task_entry("acquire-task");
    auto acquire = emit_op("swapchain-acquire");
    access.modifies(acquire, swapchain_host) |= true;
    access.writes(acquire, target_host) |= true;
    // cmb.image_discard(acquire, target) |= true;
    // NOTE: image_discard would be more precice but iam unsure about it's exact
    // semantics.
    cmb.image_write_access(acquire, target, cmb.access_none,
                           cmb.image_layout_undefined) |= true;
  }

  {
    emit_task_entry("render-task");
    auto cmdpool = model.let<CommandPool>("frame-cmdpool");
    auto cmdpool_host = model.let<MemoryLocation>("frame-cmdpool-loc");
    auto alloc_cmd = emit_op("alloc-render-cmd");
    cmd.allocs(alloc_cmd, cmdpool, gfx_cmdbuf) |= true;
    access.modifies(alloc_cmd, cmdpool_host) |= true;
    access.writes(alloc_cmd, gfx_cmdbuf_host) |= true;

    auto begin = emit_op("begin-gfx");
    cmd.records(begin, gfx_cmdbuf) |= true;
    access.modifies(begin, gfx_cmdbuf_host) |= true;


    auto begin_rendering = emit_op("begin_rendering");
    cmd.records(begin_rendering, gfx_cmdbuf) |= true;
    cmb.image_write_access(begin_rendering, target, cmb.access_attachment,
                           cmb.image_layout_attachment) |= true;
    access.modifies(begin_rendering, gfx_cmdbuf_host) |= true;
    access.reads(begin_rendering, target_host) |= true;

    auto bind_vertex = emit_op("bind-vertex");
    cmd.records(bind_vertex, gfx_cmdbuf) |= true;
    cmb.buffer_read_access(bind_vertex, vertex_buffer,
                           cmb.access_vertex_attribute) |= true;
    access.modifies(bind_vertex, gfx_cmdbuf_host) |= true;
    access.reads(bind_vertex, vertex_buffer_host) |= true;

    auto bind_index = emit_op("bind-index");
    cmd.records(bind_index, gfx_cmdbuf) |= true;
    cmb.buffer_read_access(bind_index, index_buffer, cmb.access_index) |= true;
    access.reads(bind_index, index_buffer_host) |= true;

    auto bind_fragment = emit_op("bind-fragment");
    cmd.records(bind_fragment, gfx_cmdbuf) |= true;
    access.modifies(bind_fragment, gfx_cmdbuf_host) |= true;
    //
    auto bind_vertex_buffers = emit_op("bind-vertex-buffers");
    cmd.records(bind_vertex_buffers, gfx_cmdbuf) |= true;
    access.modifies(bind_vertex_buffers, gfx_cmdbuf_host) |= true;

    auto draw_call1 = emit_op("draw1");
    cmd.records(draw_call1, gfx_cmdbuf) |= true;
    access.modifies(draw_call1, gfx_cmdbuf_host) |= true;

    auto draw_call2 = emit_op("draw2");
    cmd.records(draw_call2, gfx_cmdbuf) |= true;
    access.modifies(draw_call2, gfx_cmdbuf_host) |= true;

    auto end_rendering = emit_op("end_rendering");
    cmd.records(end_rendering, gfx_cmdbuf) |= true;
    access.modifies(end_rendering, gfx_cmdbuf_host) |= true;

    auto barrier2 = emit_op("pipeline-barrier2");
    cmd.records(barrier2, gfx_cmdbuf) |= true;
    cmb.pipeline_barrier(barrier2) |= true;
    access.modifies(barrier2, gfx_cmdbuf_host) |= true;

    auto end = emit_op("end-gfx");
    cmd.records(end, gfx_cmdbuf) |= true;
    access.modifies(end, gfx_cmdbuf_host) |= true;
  }

  auto mesh_cmdbuf = model.let<CommandBuffer>("mesh-cmdbuf");
  auto mesh_cmdbuf_host = model.let<MemoryLocation>("mesh-cmdbuf-loc");
  {
    emit_task_entry("mesh-task");
    auto cmdpool = model.let<CommandPool>("frame-cmdpool");
    auto cmdpool_host = model.let<MemoryLocation>("frame-cmdpool-loc");
    auto alloc_cmd = emit_op("alloc-mesh-cmd");
    cmd.allocs(alloc_cmd, cmdpool, mesh_cmdbuf) |= true;
    access.modifies(alloc_cmd, cmdpool_host) |= true;
    access.writes(alloc_cmd, mesh_cmdbuf_host) |= true;

    auto begin = emit_op("begin-mesh");
    cmd.records(begin, mesh_cmdbuf) |= true;
    access.modifies(begin, mesh_cmdbuf_host) |= true;

    auto bind_compute = emit_op("bind-compute");
    cmd.records(bind_compute, mesh_cmdbuf) |= true;
    access.modifies(bind_compute, mesh_cmdbuf_host) |= true;

    auto mesh_pass = emit_op("dispatch-mesh");
    cmd.records(mesh_pass, mesh_cmdbuf) |= true;
    cmb.buffer_write_access(mesh_pass, vertex_buffer, cmb.access_shader) |=
        true;
    cmb.buffer_write_access(mesh_pass, index_buffer, cmb.access_shader) |= true;
    access.modifies(mesh_pass, mesh_cmdbuf_host) |= true;
    access.reads(mesh_pass, vertex_buffer) |= true;
    access.reads(mesh_pass, index_buffer) |= true;

    auto barrier = emit_op("pipeline-barrier");
    cmd.records(barrier, mesh_cmdbuf) |= true;
    cmb.pipeline_barrier(barrier) |= true;
    access.modifies(barrier, mesh_cmdbuf_host) |= true;

    auto end = emit_op("end-mesh");
    cmd.records(end, mesh_cmdbuf) |= true;
    access.modifies(end, mesh_cmdbuf_host) |= true;
  }

  Timepoint *mesh_done = model.let<Timepoint>("mesh-task-done");
  MemoryLocation *mesh_done_host =
      model.let<MemoryLocation>("mesh-task-done-loc");
  {
    emit_task_entry("mesh-task-submit");
    auto submit = emit_op("submit-mesh");
    cmd.submits(submit, mesh_queue, mesh_cmdbuf) |= true;
    cmd.signals(submit, mesh_queue, mesh_done) |= true;

    access.reads(submit, mesh_cmdbuf_host) |= true;
    access.modifies(submit, mesh_queue_host) |= true;
    access.writes(submit, mesh_done_host) |= true;
  }

  {

    emit_task_entry("render-task-submit");

    auto wait_mesh = emit_op("wait-for-mesh");
    access.modifies(wait_mesh, queue_host) |= true;
    cmd.waits(wait_mesh, queue, mesh_done) |= true;
    // cmd.host_waits(wait, mesh_done) |= true;
    access.reads(wait_mesh, mesh_done_host) |= true;


    auto wait_swap = emit_op("wait-for-swap");
    access.modifies(wait_swap, queue_host) |= true;
    // cmd.waits_on_signal(wait_swap, mesh


    auto submit = emit_op("submit-rendering");
    cmd.submits(submit, queue, gfx_cmdbuf) |= true;
    access.reads(submit, gfx_cmdbuf_host) |= true;
    access.modifies(submit, queue_host) |= true;

    // 1. somehow has to wait on swapchain ready signal.

    // 2. presentation somehow has to be queue-ordered or maybe not?
    auto present = emit_op("present");
    cmd.present(present, queue) |= true;
    access.modifies(present, queue_host) |= true;
    access.reads(present, target_host) |= true;
    cmb.image_write_access(present, target, cmb.access_none,
                           cmb.image_layout_present) |= true;


  }

  auto start = std::chrono::high_resolution_clock::now();

  model.given([&](flowlog::Any<Task> t1, flowlog::Any<Task> t2,
                  flowlog::Any<Operation> a, flowlog::Any<Operation> b,
                  flowlog::Any<Timepoint> timepoint,
                  flowlog::Any<CommandBuffer> cmd0,
                  flowlog::Any<CommandBuffer> cmd1, flowlog::Any<Buffer> buffer,
                  flowlog::Any<Image> image, flowlog::Any<ImageLayout> layout0,
                  flowlog::Any<ImageLayout> layout1,
                  flowlog::Any<Access> access0, flowlog::Any<Access> access1) {
    fmt::println("");

    for (const auto &m : *op.happens_before(a, b)) {
      fmt::println("{} op.happens-before {}", m[a]->name, m[b]->name);
    }

    fmt::println("");

    for (const auto &m : *task.task(t1)) {
      fmt::println("materialized-task: {}", m[t1]->name);
    }
    fmt::println("");

    for (const auto &m : *task.task_contains(t1, a)) {
      fmt::println("{} contains {}", m[t1]->name, m[a]->name);
    }
    fmt::println("");

    for (const auto &m : *task.task_dependency(t1, t2)) {
      fmt::println("{} depends on {}", m[t2]->name, m[t1]->name);
    }

    fmt::println("");

    for (const auto &m : *cmd.submitted_before(cmd0, cmd1)) {
      fmt::println("{} submitted-before {}", m[cmd0]->name, m[cmd1]->name);
    }

    fmt::println("");

    for (const auto &m : *cmd.signaled_at(timepoint, a)) {
      fmt::println("{} signaled_at {}", m[timepoint]->name, m[a]->name);
    }

    fmt::println("");

    for (const auto &m : *cmd.inter_queue_happens_before(cmd0, cmd1)) {
      fmt::println("{} inter-queue-happens-before {}", m[cmd0]->name,
                   m[cmd1]->name);
    }

    fmt::println("");

    for (const auto &m : *cmd.happens_before(a, b)) {
      fmt::println("{} cmd.happens_before {}", m[a]->name, m[b]->name);
    }

    fmt::println("");

    for (const auto &m : *cmb.barrier_scope(a, b)) {
      fmt::println("barrier-scope({}) includes {}", m[a]->name, m[b]->name);
    }

    fmt::println("");

    for (const auto &m : *cmb.buffer_barrier(a, buffer, access0, access1)) {
      fmt::println("{} is-buffer-barrier-on {} [src={}, dst={}]", m[a]->name,
                   m[buffer]->name, m[access0]->name, m[access1]->name);
    }

    for (const auto &m :
         *cmb.image_barrier(a, image, access0, layout0, access1, layout1)) {
      fmt::println("{} is-image-barrier-on {} [src=({},{}), dst=({},{})]",
                   m[a]->name, m[image]->name, m[access0]->name,
                   m[layout0]->name, m[access1]->name, m[layout1]->name);
    }

    fmt::println("");
  });

  auto end = std::chrono::high_resolution_clock::now();

  fmt::println(
      "took: {}ms",
      std::chrono::duration_cast<std::chrono::duration<float, std::milli>>(
          end - start)
          .count());

  fmt::println("cache-usage: {}", model.cacheUsage());
}
