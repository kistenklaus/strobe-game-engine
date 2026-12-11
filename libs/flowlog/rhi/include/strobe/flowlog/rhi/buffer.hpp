#pragma once

#include "strobe/core/memory/arc.hpp"
#include "strobe/core/memory/rc.hpp"
#include "strobe/flowlog/flowlog.hpp"
#include "strobe/flowlog/frontend/intrinsics/rhi.hpp"
#include "strobe/flowlog/lang/inttypes.hpp"
#include "strobe/rhi/objects/buffer.hpp"

namespace strobe::flowlog {

class Buffer {
public:
  friend class Device;

  Buffer() : m_context() {}

  using runtime_type = rhi::Buffer;

  static Buffer external(std::string_view name) noexcept {
    Object<const rhi::Buffer *> external =
        flowlog::external<const rhi::Buffer *>(name);
    Buffer buffer{intrinsics::decl_buffer(),
                  static_op([](const rhi::Buffer *const &external) noexcept
                                -> rhi::Buffer { return *external; },
                            external)};
    flowlog::intrinsics::bind_buffer(buffer.m_context->buffer,
                                     buffer.m_context->object._location());
    buffer.m_context->discard_location = false;
    return buffer;
  }

  explicit operator Object<runtime_type>() const noexcept {
    assert(m_context);
    return m_context->object;
  }

  explicit operator bool() const noexcept {
    return static_cast<bool>(m_context);
  }

  void discard() {
    flowlog::intrinsics::discard_buffer(m_context->buffer,
                                        m_context->object._location());
  }

  Buffer prev() const noexcept {
    assert(m_context);
    if (!m_context->temporal.has_value()) {
      m_context->temporal.emplace(
          flowlog::static_op([]() -> rhi::Buffer { return {}; }));
    }
    Buffer temporal{m_context->buffer, m_context->temporal.value()};
    temporal.m_context->discard_location = false;
    return temporal;
  }

  flowlog::u64 size() const noexcept {
    assert(m_context);
    return flowlog::op(
        [](const rhi::Buffer &buffer) noexcept -> ::uint64_t {
          return buffer.size();
        },
        m_context->object);
  }

private:
  explicit Buffer(intrinsics::buffer buffer,
                  Object<runtime_type> object) noexcept
      : m_context(make_rc<Context>(buffer, object)) {}

  struct Context {
    intrinsics::buffer buffer;
    Object<rhi::Buffer> object;
    std::optional<Object<rhi::Buffer>> temporal = std::nullopt;
    bool discard_location = true;
    ~Context() noexcept {
      if (temporal.has_value()) {
        flowlog::op(
            [](rhi::Buffer &prev, const rhi::Buffer &current) noexcept {
              prev = current; // rhi::Buffer is reference counted.
            },
            temporal.value(), object);
        flowlog::intrinsics::bind_buffer(buffer, temporal->_location());
      }

      if (discard_location) {
        flowlog::discard(object);
      }
    }
  };
  Rc<Context> m_context;
};

} // namespace strobe::flowlog
