#pragma once

#include "strobe/core/memory/rc.hpp"
#include "strobe/flowlog/flowlog.hpp"
#include "strobe/flowlog/rhi/detail/descriptor_record.hpp"
#include "strobe/rhi/objects/resource_descriptor.hpp"
#include "strobe/rhi/types/descriptor_type.hpp"

namespace strobe::flowlog {

class ResourceDescriptor {
public:
  friend class Device;
  friend class CommandBuffer;
  using runtime_type = rhi::ResourceDescriptor;

  ResourceDescriptor() : m_context() {}

  explicit operator Object<runtime_type>() const noexcept {
    assert(m_context);
    return m_context->object;
  }

  rhi::DescriptorType type() const noexcept {
    assert(m_context);
    return m_context->record.type();
  }

private:
  struct Context {
    Object<rhi::ResourceDescriptor> object;
    detail::DescriptorRecord record;


    ~Context() {
      flowlog::discard(object);
    }
  };

  explicit ResourceDescriptor(Object<rhi::ResourceDescriptor> object,
                              detail::DescriptorRecord record) noexcept
      : m_context(make_rc<Context>(object, record)) {}

  Rc<Context> m_context;
};

} // namespace strobe::flowlog
