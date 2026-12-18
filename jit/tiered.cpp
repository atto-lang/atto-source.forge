#include "jit/tiered.hpp"
#include <limits>
#include <stdexcept>
namespace oresforge::jit {
Tier Policy::request(std::uint64_t calls) const {
  if (calls>=optimize_after) return Tier::OptimizedRequested;
  if (calls>=baseline_after) return Tier::BaselineRequested;
  return Tier::Interpreter;
}
std::int64_t Executor::run(const Program& p) {
  if (calls_==std::numeric_limits<std::uint64_t>::max())
    throw std::overflow_error("counter exhausted");
  // A failed checked evaluation must not change the profile or call count.
  const std::int64_t result=interpret(p);
  if (!active_program_ || *active_program_!=p) {
    // Copy before publishing; no borrowed pointer to mutable caller IR.
    Program snapshot=p;
    active_program_=std::move(snapshot);
    profile_calls_=0;
  }
  ++calls_;
  ++profile_calls_; // bounded by the checked lifetime call count
  return result; // No executable JIT exists yet.
}
}
