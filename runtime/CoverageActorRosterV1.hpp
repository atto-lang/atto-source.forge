#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace oresforge::runtime::coverage_v1 {
using Digest = std::array<std::uint8_t, 32>;
enum class Status { Pending, Complete, Saturated };
// Single-owner coordinator, not a thread-safe scheduler or receipt authenticator.
// Call admit only at successful actor admission, before guest execution; a denial
// must abort that admission. Retire only after that actor's writers quiesce.
// Never reopen a run or reuse an incarnation. No heap or per-hit work here.
template<std::size_t N, std::size_t Capacity> class Roster {
    static_assert(N > 0 && Capacity > 0);
    struct Entry { std::uint64_t id = 0; bool retired = false; };
    Digest map_, session_;
    std::array<Entry, Capacity> entries_{};
    std::array<std::uint32_t, N> sum_{};
    std::size_t count_ = 0, retired_ = 0;
    bool frozen_ = false;
    static constexpr auto max = std::numeric_limits<std::uint32_t>::max();
public:
    Roster(Digest map, Digest session) noexcept : map_(map), session_(session) {}
    Roster(const Roster&) = delete;
    Roster& operator=(const Roster&) = delete;
    bool admit(std::uint64_t id) noexcept {
        if (frozen_ || count_ == Capacity || id == 0 ||
            (count_ != 0 && id <= entries_[count_-1].id)) return false;
        entries_[count_++] = {id, false};
        return true;
    }
    void freeze() noexcept { frozen_ = true; }
    bool retire(std::uint64_t id, const Digest& map, const Digest& session,
                Status status, const std::array<std::uint32_t, N>& hits) noexcept {
        if (map != map_ || session != session_ ||
            (status != Status::Complete && status != Status::Saturated)) return false;
        bool saturated = false;
        for (auto h : hits) saturated = saturated || h == max;
        if (saturated != (status == Status::Saturated)) return false;
        std::size_t lo=0, hi=count_;
        while(lo<hi) {
            const auto mid=lo+(hi-lo)/2;
            if(entries_[mid].id<id) lo=mid+1; else hi=mid;
        }
        const auto i=lo;
        if (i == count_ || entries_[i].id != id || entries_[i].retired) return false;
        for (std::size_t j = 0; j < N; ++j)
            sum_[j] = hits[j] > max - sum_[j] ? max : sum_[j] + hits[j];
        entries_[i].retired = true;
        ++retired_;
        return true;
    }
    Status snapshot(std::array<std::uint32_t, N>& out) const noexcept {
        if (!frozen_ || count_ == 0 || retired_ != count_) return Status::Pending;
        out = sum_;
        for (auto h : sum_) if (h == max) return Status::Saturated;
        return Status::Complete;
    }
};
} // namespace oresforge::runtime::coverage_v1
