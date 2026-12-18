#include "runtime/CoverageActorRosterV1.hpp"
#include <cstdlib>
#include <iostream>
#include <map>
#include <set>
#include <tuple>
#include <vector>
using namespace oresforge::runtime::coverage_v1;
static void require(bool b) { if (!b) std::abort(); }
constexpr auto max = std::numeric_limits<std::uint32_t>::max();
const Digest map{1}, session{2}, stale{3};
using Bank = std::array<std::uint32_t,2>;
using R = Roster<2,2>;
// Independent oracle retains each complete receipt and computes widened sums
// only when the whole roster is frozen and retired. Actual code folds early.
struct Oracle {
    bool frozen = false;
    std::map<std::uint64_t, bool> admitted;
    std::map<std::uint64_t, Bank> receipts;
    bool admit(std::uint64_t id) {
        if (frozen || id == 0 || admitted.size() == 2 ||
            (!admitted.empty() && id <= admitted.rbegin()->first)) return false;
        admitted.emplace(id,true); return true;
    }
    bool retire(std::uint64_t id, bool valid, Bank hits) {
        if (!valid || !admitted.count(id) || receipts.count(id)) return false;
        receipts.emplace(id,hits); return true;
    }
    Status snapshot(Bank& out) const {
        if (!frozen || admitted.empty() || admitted.size() != receipts.size()) return Status::Pending;
        std::array<std::uint64_t,2> total{};
        for (const auto& kv : receipts) for (std::size_t i=0;i<2;++i) total[i] += kv.second[i];
        for (std::size_t i=0;i<2;++i) out[i] = static_cast<std::uint32_t>(total[i] >= max ? max : total[i]);
        return total[0]>=max || total[1]>=max ? Status::Saturated : Status::Complete;
    }
    auto key() const { return std::make_tuple(frozen,admitted,receipts); }
};
static void apply(R& r, Oracle& o, unsigned action) {
    if (action < 4) require(r.admit(action) == o.admit(action));
    else if (action == 4) { r.freeze(); o.frozen = true; }
    else {
        const auto id = std::uint64_t{1} + (action-5)%3;
        const bool wrong = action>=11 && action<=13;
        const bool pending = action==14;
        const Bank hits = action>=8 && action<=10 ? Bank{max-1,1} : Bank{1,0};
        require(r.retire(id,map,wrong?stale:session,pending?Status::Pending:Status::Complete,hits) ==
            o.retire(id,!wrong&&!pending,hits));
    }
    Bank actual{71,83}, expected{71,83};
    require(r.snapshot(actual)==o.snapshot(expected));
    require(actual==expected);
}
int main() {
    // Exhaust the reachable oracle states. Reconstruct implementation from the
    // trace rather than copying a live single-owner roster.
    using Key=decltype(Oracle{}.key());
    std::set<Key> seen{Oracle{}.key()};
    std::vector<std::vector<unsigned>> queue(1);
    std::size_t transitions=0;
    for (std::size_t pos=0;pos<queue.size();++pos) {
        const auto trace=queue[pos];
        for (unsigned action=0;action<15;++action) {
            R r(map,session); Oracle o;
            for (auto step:trace) apply(r,o,step);
            apply(r,o,action); ++transitions;
            if (seen.insert(o.key()).second) { auto next=trace; next.push_back(action); queue.push_back(next); }
        }
    }
    R r(map,session); Bank out{71,83};
    require(r.admit(1)); require(r.admit(2)); require(!r.admit(3));
    require(!r.retire(1,map,session,Status::Saturated,{1,0}));
    require(!r.retire(1,map,session,Status::Complete,{max,0}));
    require(!r.retire(1,stale,session,Status::Complete,{1,0}));
    require(r.retire(1,map,session,Status::Saturated,{max,0}));
    require(r.snapshot(out)==Status::Pending && out==Bank{71,83});
    r.freeze(); require(!r.admit(3));
    require(r.snapshot(out)==Status::Pending && out==Bank{71,83});
    require(r.retire(2,map,session,Status::Complete,{1,2}));
    require(r.snapshot(out)==Status::Saturated && out==Bank{max,2});
    require(!r.retire(2,map,session,Status::Complete,{1,2}));
    require(r.snapshot(out)==Status::Saturated && out==Bank{max,2});
    // Retiring unknown IDs between existing ordered entries must not fold.
    R gap(map,session);
    require(gap.admit(2) && gap.admit(4));
    require(!gap.retire(3,map,session,Status::Complete,{9,9}));
    require(!gap.retire(1,map,session,Status::Complete,{9,9}));
    require(!gap.retire(5,map,session,Status::Complete,{9,9}));
    require(gap.retire(4,map,session,Status::Complete,{2,3}));
    gap.freeze();
    require(gap.retire(2,map,session,Status::Complete,{1,2}));
    require(gap.snapshot(out)==Status::Complete && out==Bank{3,5});
    require(seen.size()==74 && transitions==seen.size()*15);
    std::cout << seen.size() << " roster states; " << transitions << " transitions; explicit loss and replay controls passed\n";
}
