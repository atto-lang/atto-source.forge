#pragma once
#include "runtime/CoverageActorRosterV1.hpp"
#include <type_traits>

namespace oresforge::runtime::coverage_v1 {
// Host lifecycle events, not compiler-issued language coverage obligations.
enum class Event : std::size_t { Enter, Return, Cancel, Fault, Retire, Count };
inline constexpr auto event_count = static_cast<std::size_t>(Event::Count);
using LifecycleHits = std::array<std::uint32_t, event_count>;

template<std::size_t Capacity> class SchedulerLifecycle {
    Roster<event_count, Capacity> roster_;
    const Digest map_, session_;
    bool poisoned_ = false, published_ = false;
public:
    using Bank = LifecycleHits;
    SchedulerLifecycle(Digest map, Digest session) noexcept
        : roster_(map, session), map_(map), session_(session) {}
    bool admit(std::uint64_t id) noexcept { return !poisoned_ && roster_.admit(id); }
    template<Event E> static void hit(Bank& bank) noexcept {
        constexpr auto i = static_cast<std::size_t>(E);
        static_assert(i < event_count);
        if (bank[i] != UINT32_MAX) ++bank[i];
    }
    // Called only after the continuation has quiesced and before actor erasure.
    // A failed internal receipt is sticky: never qualify a partial aggregate.
    void retire(std::uint64_t id, Bank& bank) noexcept {
        hit<Event::Retire>(bank);
        auto status = Status::Complete;
        for (auto value : bank) if (value == UINT32_MAX) status = Status::Saturated;
        if (!roster_.retire(id, map_, session_, status, bank)) poisoned_ = true;
    }
    // A fault during shutdown is not evidence of successful cleanup.
    void invalidate() noexcept { poisoned_ = true; }
    bool failed() const noexcept { return poisoned_; }
    void freeze() noexcept { roster_.freeze(); }
    Status snapshot(LifecycleHits& out) const noexcept {
        return poisoned_ ? Status::Pending : roster_.snapshot(out);
    }
    // Local once-only qualification handoff; diagnostic snapshots remain readable.
    // A failed external persistence transaction needs a separate host protocol.
    Status publish(LifecycleHits& out) noexcept {
        if (published_) return Status::Pending;
        const auto status = snapshot(out);
        if (status != Status::Pending) published_ = true;
        return status;
    }
};
// Coverage-disabled scheduler has no counter bank, roster or admission work.
template<> class SchedulerLifecycle<0> {
public:
    struct Bank {};
    SchedulerLifecycle(Digest, Digest) noexcept {}
};
static_assert(std::is_empty_v<SchedulerLifecycle<0>>);
static_assert(std::is_empty_v<SchedulerLifecycle<0>::Bank>);
} // namespace oresforge::runtime::coverage_v1
