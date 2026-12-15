#pragma once
#include <cstdint>
#include <limits>
#include <optional>

namespace oresforge::runtime {
// Host arithmetic only: no clock, scheduler ownership or timer registration.
// The first release is 1; the successor must fit in signed 64 bits.
struct PhaseLockedReleaseV1 {
  std::uint64_t index;
  std::uint64_t delay_ns;
  std::uint64_t skipped;
};

[[nodiscard]] constexpr std::optional<PhaseLockedReleaseV1> phase_locked_next_v1(
    std::uint64_t period, std::uint64_t last, std::uint64_t elapsed) noexcept {
  constexpr auto max = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
  if (period == 0 || period > max || last >= max || elapsed > max) return std::nullopt;
  const auto next = last + 1;
  const auto due = elapsed / period;
  const auto index = next > due ? next : due;
  if (index >= max || index > max / period) return std::nullopt;
  const auto release = index * period;
  return PhaseLockedReleaseV1{index, release > elapsed ? release - elapsed : 0, index - next};
}
} // namespace oresforge::runtime
