#pragma once

#include <cinttypes>
#include <compare>
#include <limits>

namespace strobe {

class EdgeId {
private:
  static constexpr uint32_t sential = std::numeric_limits<uint32_t>::max();

public:
  EdgeId() noexcept : m_index(sential) {}

  explicit EdgeId(uint32_t index) noexcept : m_index(index) {}
  template <std::integral I>
  explicit EdgeId(I index) noexcept : m_index(static_cast<uint32_t>(index)) {}

  [[nodiscard]] uint32_t operator*() const noexcept { return m_index; }

  [[nodiscard]] friend auto operator<=>(const EdgeId &lhs,
                                        const EdgeId &rhs) noexcept = default;
  [[nodiscard]] explicit operator bool() const { return m_index != sential; }

private:
  uint32_t m_index;
};

} // namespace strobe
