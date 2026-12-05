#include "AmortizedCooperationGate.hpp"
#include <cstdint>
#include <iostream>
#include <stdexcept>

int main() {
  using oresforge::runtime::AmortizedCooperationGate;
  std::uint64_t checks = 0, polls = 0, resets = 0;
  for (std::uint32_t seed = 1; seed <= 64; ++seed) {
    auto rng = seed;
    auto next = [&]() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; };
    AmortizedCooperationGate meter;
    std::uint64_t logical = 0, local = 0;
    for (int turn = 0; turn < 1024; ++turn) {
      const auto size = next() % 1025;
      meter.begin_dispatch(); ++resets; local = 0;
      if (meter.completed_backedges() != 0 || meter.fairness_expired())
        throw std::runtime_error("dispatch reset mismatch");
      for (std::uint32_t i = 0; i < size; ++i) {
        ++logical; ++local; ++checks;
        const bool due = meter.completed_backedge_needs_slow_poll();
        if (due != (logical % 128 == 0)) throw std::runtime_error("poll phase mismatch");
        if (meter.completed_backedges() != local) throw std::runtime_error("charge mismatch");
        if (meter.fairness_expired() != (local >= 512)) throw std::runtime_error("fairness mismatch");
        if (due) ++polls;
      }
    }
  }
  if (checks == 0 || polls == 0 || resets != 65536) return 2;
  std::cout << "HOST_ONLY_IRREGULAR_PARTITION_PASS checks=" << checks << " polls=" << polls << " resets=" << resets << '\n';
}
