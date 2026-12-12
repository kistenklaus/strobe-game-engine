#pragma once

#include "strobe/flowlog/compiler/ast/location.hpp"
#include "strobe/flowlog/frontend/intrinsics/enums.hpp"
#include <cassert>
#include <cstdint>
#include <utility>
#include <variant>

namespace strobe::flowlog::ast {

enum class DeviceObjectKind {
  Buffer,
  CommandBuffer,
  Queue,
  Timepoint,
};

struct DeviceObject {
  DeviceObjectKind kind;
  std::uint32_t index;
};

enum class IntrinsicKind {
  BindBuffer,
  BindBufferDescriptor,
  BindTimepoint,
  DiscardBuffer,
  LifetimeOf,
  BufferAccess,
  QueueSubmit,
  QueueWait,
  QueueTimeline,
  FenceWait,
  BarrierAt,
};

class Intrinsic {
public:
  struct BindBuffer {
    const DeviceObject *buffer;
    Location *location;
  };

  struct BindBufferDescriptor {
    const DeviceObject *buffer;
    Location *location;
  };

  struct BindTimepoint {
    const DeviceObject *timepoint;
    Location *location;
  };

  struct DiscardBuffer {
    const DeviceObject *buffer;
    Location *serial;
  };

  struct LifetimeOf {
    const DeviceObject *buffer;
    Location *result;
  };

  struct BufferAccess {
    const DeviceObject *cmd;
    const DeviceObject *buffer;
    intrinsics::PipelineStage stage;
    intrinsics::Access access;
  };

  struct QueueSubmit {
    const DeviceObject *queue;
    const DeviceObject *cmd;
    const DeviceObject *timepoint;
    Location *serial;
  };

  struct QueueWait {
    const DeviceObject *queue;
    const DeviceObject *timepoint;
  };

  struct QueueTimeline {
    const DeviceObject *queue;
    const DeviceObject *result;
  };

  struct FenceWait {
    const DeviceObject *timepoint;
    Location *serial;
  };

  struct BarrierAt {
    const DeviceObject *cmd;
    Location *result;
  };

  // The alternatives follow the order of IntrinsicKind.
  using Payload = std::variant<BindBuffer, BindBufferDescriptor, BindTimepoint,
                               DiscardBuffer, LifetimeOf, BufferAccess,
                               QueueSubmit, QueueWait, QueueTimeline, FenceWait,
                               BarrierAt>;

  explicit Intrinsic(Payload payload) noexcept : m_payload(std::move(payload)) {}

  IntrinsicKind kind() const noexcept {
    return static_cast<IntrinsicKind>(m_payload.index());
  }

  Location *host_result() const noexcept {
    if (const auto *query = std::get_if<LifetimeOf>(&m_payload)) {
      return query->result;
    }
    if (const auto *query = std::get_if<BarrierAt>(&m_payload)) {
      return query->result;
    }
    return nullptr;
  }

  template <typename T> const T &get() const noexcept {
    assert(std::holds_alternative<T>(m_payload));
    return std::get<T>(m_payload);
  }

private:
  Payload m_payload;
};

} // namespace strobe::flowlog::ast
