#pragma once
#include "compiler/ir.hpp"
#include <cstdint>
#include <optional>
namespace oresforge::jit {
enum class Tier { Interpreter, BaselineRequested, OptimizedRequested };
struct Policy {
  std::uint64_t baseline_after=10;
  std::uint64_t optimize_after=100;
  Tier request(std::uint64_t calls) const;
};
// Trusted single-threaded stage-0 profile. Requests are not compiled tiers.
class Executor {
 public:
  explicit Executor(Policy policy={}): policy_(policy) {}
  std::int64_t run(const Program&);
  Tier requested_tier() const { return policy_.request(profile_calls_); }
  Tier effective_tier() const { return Tier::Interpreter; }
  std::uint64_t call_count() const { return calls_; }
  std::uint64_t profile_call_count() const { return profile_calls_; }
  // Explicit generation boundary, including a reload of identical IR.
  void reset_profile() noexcept { active_program_.reset(); profile_calls_=0; }
 private:
  Policy policy_;
  std::uint64_t calls_=0;
  std::uint64_t profile_calls_=0;
  std::optional<Program> active_program_;
};
}
