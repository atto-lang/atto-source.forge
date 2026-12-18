#include "runtime/AmortizedCooperationGate.hpp"
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <iostream>

using Gate = oresforge::runtime::AmortizedCooperationGate;
static_assert(Gate::saturating_add(std::numeric_limits<std::uint64_t>::max()-127,128)
              == std::numeric_limits<std::uint64_t>::max());
static_assert(Gate::saturating_add(std::numeric_limits<std::uint64_t>::max(),128)
              == std::numeric_limits<std::uint64_t>::max());
static_assert(Gate::saturating_add(512,127)==639);

namespace oresforge::runtime {
struct AmortizedCooperationGateTestAccess {
  static void near_saturation(AmortizedCooperationGate& g) {
    g.completed_batches_ = std::numeric_limits<std::uint64_t>::max() - 16;
    g.remaining_ = 1;
    g.dispatch_segment_start_ = 17;
  }
};
}

int main() {
  Gate gate;
  std::uint64_t polls = 0;
  for (int i = 1; i <= 1'000'000; ++i) {
    const bool due = gate.completed_backedge_needs_slow_poll();
    if (due != (i % 128 == 0)) throw std::runtime_error("unexpected slow poll");
    if (gate.completed_backedges()!=static_cast<std::uint64_t>(i))
      throw std::runtime_error("incomplete window was not accounted for");
    if (due) ++polls;
    if (gate.fairness_expired() != (i >= 512))
      throw std::runtime_error("incorrect fairness cap");
  }
  if (polls != 7'812 || gate.completed_backedges() != 1'000'000)
    throw std::runtime_error("checkpoint cadence mismatch");
  Gate other;
  for (int i = 1; i <= 128; ++i) {
    if (other.completed_backedge_needs_slow_poll() != (i == 128))
      throw std::runtime_error("independent actor quantum crossed lanes");
  }
  if (other.completed_backedges()!=128 || gate.completed_backedges()!=1'000'000)
    throw std::runtime_error("independent actor quantum shared state");
  gate.begin_dispatch();
  if (gate.completed_backedges()!=0 || gate.fairness_expired())
    throw std::runtime_error("dispatch reset kept expired fairness");
  // 1,000,000 mod 128 = 64: dispatch resets fairness, not poll phase.
  for (int i = 1; i <= 128; ++i) {
    if (gate.completed_backedge_needs_slow_poll() != (i==64))
      throw std::runtime_error("lost carried phase after reset");
    if (gate.completed_backedges()!=static_cast<std::uint64_t>(i))
      throw std::runtime_error("partial count after reset");
  }
  Gate short_slices;
  std::uint64_t total=0;
  for(int turn=0;turn<10000;++turn) {
    short_slices.begin_dispatch();
    for(int i=1;i<=127;++i) {
      ++total;
      if(short_slices.completed_backedge_needs_slow_poll()!=(total%128==0) ||
         short_slices.completed_backedges()!=static_cast<std::uint64_t>(i))
        throw std::runtime_error("short slice bypassed poll or count");
    }
  }
  // A carried prefix must never be subtracted after saturation.
  Gate saturated;
  oresforge::runtime::AmortizedCooperationGateTestAccess::near_saturation(saturated);
  const auto max = std::numeric_limits<std::uint64_t>::max();
  if (saturated.completed_backedges()!=max || !saturated.completed_backedge_needs_slow_poll() ||
      saturated.completed_backedges()!=max || !saturated.fairness_expired())
    throw std::runtime_error("saturation decreased the dispatch count");
  for (int j=0;j<111;++j) {
    if (saturated.completed_backedge_needs_slow_poll() || saturated.completed_backedges()!=max)
      throw std::runtime_error("saturated phase cadence");
  }
  saturated.begin_dispatch();
  for (int j=1;j<=17;++j) {
    if (saturated.completed_backedge_needs_slow_poll()!=(j==17) ||
        saturated.completed_backedges()!=static_cast<std::uint64_t>(j))
      throw std::runtime_error("saturated reset lost phase");
  }
  std::uint64_t cases=0, transitions=0;
  for (unsigned initial=0;initial<128;++initial) {
    for (unsigned partition=1;partition<128;++partition) {
      Gate q;
      std::uint64_t task=0;
      for(unsigned j=0;j<initial;++j) {
        ++task;
        if(q.completed_backedge_needs_slow_poll()!=(task%128==0))
          throw std::runtime_error("initial phase");
      }
      for(unsigned turn=0;turn<9;++turn) {
        q.begin_dispatch();
        if(q.completed_backedges()!=0) throw std::runtime_error("reset count");
        const unsigned count=turn==8?640:partition;
        for(unsigned local=1;local<=count;++local) {
          ++task; ++transitions;
          if(q.completed_backedge_needs_slow_poll()!=(task%128==0) ||
             q.completed_backedges()!=local || q.fairness_expired()!=(local>=512))
            throw std::runtime_error("partition oracle mismatch");
        }
      }
      ++cases;
    }
  }
  if(cases!=16256 || transitions!=18726912) throw std::runtime_error("coverage");
  std::cout<<"FORGE_HOST_PARTITION_PASS cases="<<cases<<" transitions="<<transitions<<"\n";
}
