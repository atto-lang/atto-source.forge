#include "runtime/PhaseLockedReleaseV1.hpp"
#include <cstdlib>
#include <iostream>

using oresforge::runtime::phase_locked_next_v1;
static void check(bool ok) { if (!ok) std::abort(); }
static_assert(phase_locked_next_v1(10, 1, 35)->index == 3);
static_assert(!phase_locked_next_v1(0, 0, 0));

int main() {
  std::uint64_t cases = 0;
  for (std::uint64_t p = 1; p <= 16; ++p) {
    for (std::uint64_t last = 0; last <= 24; ++last) {
      for (std::uint64_t elapsed = 0; elapsed <= 256; ++elapsed) {
        // Enumerate releases instead of reusing the production quotient.
        auto index = last + 1;
        auto release = index * p;
        while (release + p <= elapsed) { ++index; release += p; }
        const auto r = phase_locked_next_v1(p, last, elapsed);
        check(r.has_value());
        check(r->index == index && r->skipped == index - last - 1);
        check(r->delay_ns == (release > elapsed ? release - elapsed : 0));
        ++cases;
      }
    }
  }
  constexpr auto m = static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
  check(!phase_locked_next_v1(0, 0, 0));
  check(!phase_locked_next_v1(m + 1, 0, 0));
  check(!phase_locked_next_v1(1, m, 0));
  check(!phase_locked_next_v1(1, 0, m + 1));
  check(!phase_locked_next_v1(1, 0, m));
  check(!phase_locked_next_v1(1, m - 1, m - 1));
  check(!phase_locked_next_v1(m, 1, 0));
  const auto last = phase_locked_next_v1(1, 0, m - 1);
  check(last && last->index == m - 1 && last->delay_ns == 0 && last->skipped == m - 2);
  const auto first = phase_locked_next_v1(m, 0, 0);
  check(first && first->index == 1 && first->delay_ns == m && first->skipped == 0);
  std::cout << "FORGE_PHASE_LOCKED_PASS enumerated=" << cases << " boundaries=9\n";
}
