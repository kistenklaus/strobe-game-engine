#pragma once

#include "strobe/core/memory/rc.hpp"
#include "strobe/flowlog/flowlog.hpp"
#include "strobe/flowlog/frontend/intrinsics/rhi.hpp"
#include "strobe/flowlog/rhi/command_buffer.hpp"
#include "strobe/flowlog/rhi/timepoint.hpp"
#include "strobe/rhi/objects/queue.hpp"

namespace strobe::flowlog {

class Queue {
public:
  friend class Device;
  using runtime_type = rhi::Queue;

  static Queue external(std::string_view name) noexcept {
    auto external = flowlog::external<const rhi::Queue *>(name);
    auto object = static_op(
        [](const rhi::Queue *const &external) { return *external; }, external);
    auto queue = intrinsics::decl_queue();
    return Queue{object, queue};
  }

  explicit operator Object<runtime_type>() const noexcept {
    assert(m_context);
    return m_context->object;
  }

  explicit operator bool() const noexcept {
    return static_cast<bool>(m_context);
  }

  void submit(CommandBuffer cmd) noexcept {
    assert(m_context);

    auto timepoint = intrinsics::decl_timepoint();
    auto timepoint_object =
        static_op([]() noexcept -> rhi::Timepoint { return {}; });
    intrinsics::bind_timepoint(timepoint, timepoint_object._location());

    flowlog::intrinsics::fence_wait(timepoint, m_context->object._location());

    flowlog::op(
        [](rhi::Timepoint &timepoint, rhi::Queue &) {
          timepoint.wait(); //
        },
        timepoint_object, m_context->object);

    flowlog::intrinsics::queue_submit(m_context->queue, cmd.m_context->cmdbuf,
                                      timepoint, m_context->object._location());

    flowlog::op(
        [](rhi::Queue &queue, rhi::CommandBuffer &cmd,
           rhi::Timepoint &timepoint) {
          timepoint = queue.submit(&cmd); //
        },
        m_context->object, cmd, timepoint_object);

    flowlog::discard(timepoint_object);
  }

  // void wait(Timepoint timepoint) noexcept {
  //   assert(m_context);
  //
  //   flowlog::intrinsics::queue_wait(m_context->queue,
  //                                   timepoint.m_context->timepoint);
  //   flowlog::op(
  //       [](rhi::Queue &queue, const rhi::Timepoint &timepoint) {
  //         queue.wait(timepoint); //
  //       },
  //       m_context->object, timepoint);
  // }

  void flush() const noexcept {
    assert(m_context);
    flowlog::op(
        [](const rhi::Queue &queue) noexcept {
          queue.flush(); //
        },
        m_context->object);
  }

private:
  struct Context {
    Object<rhi::Queue> object;
    intrinsics::queue queue;
  };

  explicit Queue(Object<rhi::Queue> object, intrinsics::queue queue) noexcept
      : m_context(make_rc<Context>(object, queue)) {}

  Rc<Context> m_context;
};

} // namespace strobe::flowlog
