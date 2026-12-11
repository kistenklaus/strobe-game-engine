#pragma once

#include "strobe/core/memory/rc.hpp"
#include "strobe/flowlog/flowlog.hpp"
#include "strobe/flowlog/frontend/intrinsics/rhi.hpp"
#include "strobe/flowlog/lang/boolean.hpp"
#include "strobe/flowlog/lang/inttypes.hpp"
#include "strobe/rhi/objects/timepoint.hpp"

namespace strobe::flowlog {

class Timepoint {
public:
  friend class Queue;
  using runtime_type = rhi::Timepoint;

  explicit operator Object<runtime_type>() const noexcept {
    assert(m_context);
    return m_context->object;
  }

  explicit operator bool() const noexcept {
    return static_cast<bool>(m_context);
  }

  // NOTE: ignore this one for now, will be much much harder if not impossible
  // to integrate information gained properly into the compiler.
  [[nodiscard]] boolean poll() const noexcept {
    assert(m_context);
    boolean completed = flowlog::op(
        [](rhi::Timepoint &timepoint) noexcept { return timepoint.poll(); },
        m_context->object);
    return completed;
  }

  // NOTE: My brain is telling me that this will be uggly especically because
  // serial here is kind of meaningless. (Maybe we should not expose timepoints
  // and have all synchronization happen internally)
  // boolean
  // wait(const i64 &timeout = std::numeric_limits<uint64_t>::max()) noexcept {
  //   assert(m_context);
  //   intrinsics::fence_wait(m_context->timepoint, m_context->object._location());
  //   boolean success = flowlog::op(
  //       [](rhi::Timepoint &timepoint, const uint64_t &timeout) {
  //         return timepoint.wait(timeout);
  //       },
  //       m_context->object, timeout);
  //   return success;
  // }

private:
  struct Context {
    Object<rhi::Timepoint> object;
    intrinsics::timepoint timepoint;
  };

  explicit Timepoint(Object<rhi::Timepoint> object,
                     intrinsics::timepoint timepoint) noexcept
      : m_context(make_rc<Context>(object, timepoint)) {}

  Rc<Context> m_context;
};

} // namespace strobe::flowlog
