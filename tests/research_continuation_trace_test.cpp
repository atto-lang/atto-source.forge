// Host-only serial differential replay; common eight-operation subset of JS #741.
#include "oreslang/runtime/NativeSelectContinuationFence.hpp"
#include <array>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <vector>

namespace {
using Fence = oreslang::runtime::NativeSelectContinuationFence<2>;
void require(bool ok) { if (!ok) std::abort(); }
struct Ticket { Fence::Ticket value; bool live; };
struct Lease { Fence::Execution value; bool live; };
void replay(const std::array<unsigned, 5>& trace) {
    Fence f;
    std::vector<Ticket> tickets;
    std::vector<Lease> leases;
    std::uint64_t generation = 1;
    bool closed = false;
    auto pending = [&] { std::size_t n=0; for (auto& t:tickets) n+=t.live; return n; };
    auto running = [&] { std::size_t n=0; for (auto& l:leases) n+=l.live; return n; };
    for (unsigned op:trace) {
        switch (op) {
        case 0: case 7: { // register or stale register
            const bool want=op==0 && !closed && pending()+running()<2;
            auto got=f.try_register_continuation(op==0?generation:generation-1);
            require((got.status==Fence::AdmissionStatus::accepted)==want);
            if (want) tickets.push_back({std::move(got.ticket),true});
            break;
        }
        case 1: { // claim last
            auto* t=tickets.empty()?nullptr:&tickets.back();
            const bool want=t && t->live && !closed;
            auto got=f.try_claim(t?t->value:Fence::Ticket{});
            require(got.valid()==want);
            if (want) { t->live=false; leases.push_back({std::move(got),true}); }
            break;
        }
        case 2: // cancel first
            if (!tickets.empty()) { auto& t=tickets.front(); require(t.value.close()==t.live); t.live=false; }
            break;
        case 3: case 4: // release first or last
            if (!leases.empty()) { auto& l=op==3?leases.front():leases.back(); require(l.value.close()==l.live); l.live=false; }
            break;
        case 5: { // advance
            const bool want=!closed && running()==0;
            require(f.advance(generation)==want);
            if (want) { ++generation; for (auto& t:tickets) t.live=false; }
            break;
        }
        case 6: // close
            require(f.close()==!closed); closed=true; for (auto& t:tickets) t.live=false;
            break;
        default: std::abort();
        }
        require(f.generation()==generation && f.closed()==closed);
        require(f.pending_tickets()==pending() && f.executing()==running());
        require(pending()+running()<=2);
        require(f.retirement_ready()==(closed && pending()==0 && running()==0));
        for (auto& t:tickets) require(t.value.active()==t.live);
        for (auto& l:leases) require(l.value.valid()==l.live);
    }
}
}
int main() {
    constexpr unsigned traces=32768;
    for (unsigned i=0;i<traces;++i) {
        std::array<unsigned,5> trace{};
        unsigned code=i;
        for (auto& op:trace) { op=code%8; code/=8; }
        replay(trace);
    }
    const auto max=std::numeric_limits<std::uint64_t>::max();
    Fence edge(max-1);
    auto stale=edge.register_continuation(max-1);
    require(edge.advance(max-1));
    require(!edge.try_claim(stale).valid());
    auto current=edge.register_continuation(max);
    require(edge.try_advance(max)==Fence::AdvanceStatus::generation_exhausted);
    require(edge.generation()==max && current.active());
    require(edge.try_claim(current).valid());
    require(edge.close() && edge.retirement_ready());
    std::cout << "FORGE_HOST_TRACE_PASS traces=32768 transitions=163840\n";
}
