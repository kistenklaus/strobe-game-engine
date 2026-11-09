#pragma once

#include <compare>
#include <cstdint>
#include <limits>

namespace strobe {

class NodeId {
private:
  static constexpr uint32_t sential = std::numeric_limits<uint32_t>::max();

public:
  NodeId() noexcept : m_index(sential) {}
  explicit NodeId(uint32_t index) noexcept : m_index(index) {}

  template <std::integral I>
  explicit NodeId(I index) noexcept : m_index(static_cast<uint32_t>(index)) {}

  [[nodiscard]] uint32_t operator*() const noexcept { return m_index; }
  [[nodiscard]] friend auto operator<=>(const NodeId &lhs,
                                        const NodeId &rhs) = default;
  [[nodiscard]] explicit operator bool() const { return m_index != sential; }

private:
  uint32_t m_index;
};

} // namespace strobe
