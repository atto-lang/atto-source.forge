#pragma once
#include "runtime/MonotonicDomainV1.hpp"
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>

namespace oresforge::runtime {
// Host-only, preallocated physical-turn credits, not guest parallelism.
// No allocation in the valid acquire/release/retire paths. Lock-freedom
// depends on the target's atomic implementation. Owner lifetime is external.
class ActorPhysicalTurnCredits final {
 public:
  static constexpr std::size_t default_maximum = 1;
  static constexpr std::size_t supported_maximum = 3;
  class Claim final {
    friend class ActorPhysicalTurnCredits;
    std::uint64_t domain_, ticket_;
    std::uint8_t slot_;
    Claim(std::uint64_t domain, std::uint64_t ticket, std::uint8_t slot) noexcept
        : domain_(domain), ticket_(ticket), slot_(slot) {}
   public:
    Claim(const Claim&) = default;
    Claim& operator=(const Claim&) = default;
  };

  explicit ActorPhysicalTurnCredits(std::size_t maximum = default_maximum)
      : maximum_(checked_maximum(maximum)), domain_(issue_domain()) {}
  ActorPhysicalTurnCredits(const ActorPhysicalTurnCredits&) = delete;
  ActorPhysicalTurnCredits& operator=(const ActorPhysicalTurnCredits&) = delete;

  std::size_t maximum() const noexcept { return maximum_; }
  bool retired() const noexcept {
    return (admission_.load(std::memory_order_acquire) & sealed_bit) != 0;
  }
  // Observational count only; never use this alone for reclamation.
  std::size_t active() const noexcept {
    std::size_t count = 0;
    for (std::size_t i = 0; i < maximum_; ++i)
      count += (tickets_[i].load(std::memory_order_acquire) & 1u) != 0;
    return count;
  }
  std::optional<Claim> try_acquire() noexcept {
    auto state = admission_.load(std::memory_order_acquire);
    for (;;) {
      if ((state & sealed_bit) || state == sealed_bit - 1) return std::nullopt;
      if (admission_.compare_exchange_weak(state, state + 1,
              std::memory_order_acq_rel, std::memory_order_acquire)) break;
    }
    // Retirement must account for acquisitions that began before sealing.
    struct Finish {
      std::atomic<std::uint64_t>& admission;
      ~Finish() noexcept { admission.fetch_sub(1, std::memory_order_acq_rel); }
    } finish{admission_};
    for (std::size_t i = 0; i < maximum_; ++i) {
      auto prior = tickets_[i].load(std::memory_order_acquire);
      if ((prior & 1u) || prior >= std::numeric_limits<std::uint64_t>::max() - 1)
        continue;
      if (!tickets_[i].compare_exchange_strong(prior, prior + 1,
              std::memory_order_acq_rel, std::memory_order_relaxed)) continue;
      Claim claim(domain_, prior + 1, static_cast<std::uint8_t>(i));
      if (retired()) {
        (void)release(claim);
        return std::nullopt;
      }
      return claim;
    }
    return std::nullopt;
  }
  bool release(Claim claim) noexcept {
    if (claim.domain_ != domain_ || claim.slot_ >= maximum_ || !(claim.ticket_ & 1u) ||
        claim.ticket_ == std::numeric_limits<std::uint64_t>::max()) return false;
    auto expected = claim.ticket_;
    return tickets_[claim.slot_].compare_exchange_strong(expected, claim.ticket_ + 1,
        std::memory_order_acq_rel, std::memory_order_relaxed);
  }
  void retire() noexcept { admission_.fetch_or(sealed_bit, std::memory_order_acq_rel); }
  // Once sealed with no in-flight acquisitions, no new ticket can appear.
  // External owners must still join callers before destroying this object.
  bool quiescent() const noexcept {
    return admission_.load(std::memory_order_acquire) == sealed_bit && active() == 0;
  }

 private:
  static constexpr std::uint64_t sealed_bit = std::uint64_t{1} << 63;
  inline static MonotonicDomainV1 domains_{};
  static std::size_t checked_maximum(std::size_t maximum) {
    if (maximum < 1 || maximum > supported_maximum)
      throw std::invalid_argument("actor physical turns must be 1..3");
    return maximum;
  }
  static std::uint64_t issue_domain() {
    const auto domain = domains_.try_issue();
    if (!domain) throw std::overflow_error("actor credit domain exhausted");
    return domain;
  }
  const std::size_t maximum_;
  const std::uint64_t domain_;
  std::array<std::atomic<std::uint64_t>, supported_maximum> tickets_{};
  std::atomic<std::uint64_t> admission_{0};
};
} // namespace oresforge::runtime
