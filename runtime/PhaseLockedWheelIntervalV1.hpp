#pragma once
#include "PhaseLockedReleaseV1.hpp"
#include "oreslang/runtime/NativeTimerWheel.h"
#include <cstdint>
#include <optional>

namespace oresforge::runtime {
// Trusted serialized owner; private one-slot borrowed timer wheel, no guest
// callback, carrier thread, allocation, or copying of live wheel storage.
class PhaseLockedWheelIntervalV1 final {
 public:
  struct Publication { std::uint64_t index, skipped, release_ns; };
  explicit PhaseLockedWheelIntervalV1(std::uint64_t epoch, std::uint64_t period) noexcept
      : epoch_(epoch), period_(period), observed_(epoch) {
    if (epoch > max || !period || period > max) return;
    OresTimerWheelStorage storage{1, deadlines_, payloads_, next_, prev_, where_, generations_};
    valid_ = ores_timer_wheel_init_with_storage(&wheel_, storage, 1, epoch);
  }
  ~PhaseLockedWheelIntervalV1() { if (valid_) ores_timer_wheel_destroy(&wheel_); }
  PhaseLockedWheelIntervalV1(const PhaseLockedWheelIntervalV1&) = delete;
  PhaseLockedWheelIntervalV1& operator=(const PhaseLockedWheelIntervalV1&) = delete;
  [[nodiscard]] bool valid() const noexcept { return valid_; }
  [[nodiscard]] std::uint64_t last_index() const noexcept { return last_; }
  [[nodiscard]] bool pending() const noexcept { return handle_ != 0; }
  [[nodiscard]] std::optional<std::uint64_t> begin(std::uint64_t now) noexcept {
    if (!valid_ || closed_ || handle_) return std::nullopt;
    const auto p = plan(now);
    if (!p) return std::nullopt;
    const auto h = ores_timer_wheel_arm(&wheel_, p->release_ns, p->index);
    if (!h) return std::nullopt;
    handle_ = h; observed_ = now; deadline_ = p->release_ns;
    return deadline_;
  }
  [[nodiscard]] std::optional<Publication> poll(std::uint64_t now) noexcept {
    if (!valid_ || closed_ || !handle_ || now < observed_ || now > max)
      return std::nullopt;
    observed_ = now;
    OresTimerExpired receipt{};
    if (!ores_timer_wheel_poll(&wheel_, now, &receipt, 1)) return std::nullopt;
    const auto h = handle_;
    handle_ = 0;
    if (receipt.handle != h || receipt.deadline_ns != deadline_ || now < deadline_) {
      closed_ = true; return std::nullopt;
    }
    const auto p = plan(now);
    if (!p || p->release_ns > now) { closed_ = true; return std::nullopt; }
    last_ = p->index;
    return p;
  }
  bool cancel() noexcept {
    if (!valid_ || !handle_) return false;
    const auto h = handle_;
    handle_ = 0;
    const bool ok = ores_timer_wheel_cancel(&wheel_, h);
    if (!ok) closed_ = true;
    return ok;
  }
  void close() noexcept { (void)cancel(); closed_ = true; }
 private:
  static constexpr auto max = static_cast<std::uint64_t>(INT64_MAX);
  std::optional<Publication> plan(std::uint64_t now) const noexcept {
    if (now < observed_ || now > max) return std::nullopt;
    const auto p = phase_locked_next_v1(period_, last_, now-epoch_);
    if (!p || p->index > (max-epoch_)/period_) return std::nullopt;
    return Publication{p->index, p->skipped, epoch_+p->index*period_};
  }
  OresTimerWheel wheel_{};
  std::uint64_t deadlines_[1]{}, payloads_[1]{};
  std::int32_t next_[1]{}, prev_[1]{}, where_[1]{};
  std::uint32_t generations_[1]{};
  std::uint64_t epoch_, period_, observed_, last_{}, handle_{}, deadline_{};
  bool valid_{}, closed_{};
};
}
