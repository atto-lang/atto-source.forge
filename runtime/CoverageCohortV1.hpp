#pragma once
#include "CoverageActorRosterV1.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>

namespace atto::coverage_v1 {
using Digest = oresforge::runtime::coverage_v1::Digest;
using Status = oresforge::runtime::coverage_v1::Status;
enum class Stop { Normal, Cancel, Panic };
template<std::size_t N> struct Receipt {
    std::uint64_t incarnation;
    Digest map, session;
    Status status;
    std::array<std::uint32_t,N> hits;
};
// Serialized, trusted coordinator substrate. Drain and cleanup acknowledgments
// must come from the real scheduler, not from guest claims. No allocation,
// locking, reset, authentication, or proof of actual cleanup is supplied here.
template<std::size_t N, std::size_t M> class Cohort final {
    static_assert(N>0 && M>0);
    enum class Phase { Active, Retiring, Drained, Cleaning, Cleaned, Failed, Receipted };
    struct Entry { std::uint64_t id=0; Phase phase=Phase::Active; };
    oresforge::runtime::coverage_v1::Roster<N,M> roster_;
    std::array<Entry,M> entries_{};
    std::size_t used_=0;
    bool frozen_=false, published_=false;
    Entry* find(std::uint64_t id) noexcept {
        std::size_t lo=0,hi=used_;
        while(lo<hi){const auto mid=lo+(hi-lo)/2;if(entries_[mid].id<id)lo=mid+1;else hi=mid;}
        return lo<used_ && entries_[lo].id==id ? &entries_[lo] : nullptr;
    }
    bool advance(std::uint64_t id, Phase from, Phase to) noexcept {
        auto* e=find(id);
        if(!e || e->phase!=from) return false;
        e->phase=to; return true;
    }
public:
    Cohort(Digest map,Digest session) noexcept : roster_(map,session) {}
    Cohort(const Cohort&)=delete;
    Cohort& operator=(const Cohort&)=delete;
    bool admit(std::uint64_t id) noexcept {
        if(frozen_ || used_==M || id==0 || (used_ && id<=entries_[used_-1].id)) return false;
        if(!roster_.admit(id)) return false;
        entries_[used_++]={id,Phase::Active}; return true;
    }
    void freeze() noexcept { frozen_=true; roster_.freeze(); }
    bool retire(std::uint64_t id,Stop why) noexcept {
        if(why!=Stop::Normal && why!=Stop::Cancel && why!=Stop::Panic) return false;
        return advance(id,Phase::Active,Phase::Retiring);
    }
    bool writers_drained(std::uint64_t id) noexcept { return advance(id,Phase::Retiring,Phase::Drained); }
    bool claim_cleanup(std::uint64_t id) noexcept { return advance(id,Phase::Drained,Phase::Cleaning); }
    bool finish_cleanup(std::uint64_t id,bool ok) noexcept { return advance(id,Phase::Cleaning,ok?Phase::Cleaned:Phase::Failed); }
    bool submit(const Receipt<N>& r) noexcept {
        auto* e=find(r.incarnation);
        if(!e || e->phase!=Phase::Cleaned) return false;
        if(!roster_.retire(r.incarnation,r.map,r.session,r.status,r.hits)) return false;
        e->phase=Phase::Receipted; return true;
    }
    // Once-only publication; failure or pending leaves output unchanged.
    std::optional<Status> publish(std::array<std::uint32_t,N>& out) noexcept {
        if(!frozen_ || published_ || !used_) return std::nullopt;
        for(std::size_t i=0;i<used_;++i) if(entries_[i].phase!=Phase::Receipted) return std::nullopt;
        const auto status=roster_.snapshot(out);
        if(status==Status::Pending) return std::nullopt;
        published_=true; return status;
    }
};
} // namespace atto::coverage_v1
