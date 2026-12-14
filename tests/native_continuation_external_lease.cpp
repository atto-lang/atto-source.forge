// Directed actual API checks for external physical execution leases.
#include "oreslang/runtime/NativeSelectContinuationFence.hpp"
#include <cstdlib>
#include <barrier>
#include <thread>
#include <iostream>
#include <limits>
#include <utility>
using F = oreslang::runtime::NativeSelectContinuationFence<2>;
static void require(bool yes) { if (!yes) std::abort(); }
static void external_advance_close_race() {
    for (int round = 0; round < 256; ++round) {
        F f;
        auto old = f.register_continuation(1);
        F::Execution physical;
        bool advanced = false, closed = false;
        std::barrier start(4);
        std::thread retain([&] { start.arrive_and_wait(); physical = f.try_retain_external(1); });
        std::thread advance([&] { start.arrive_and_wait(); advanced = f.advance(1); });
        std::thread stop([&] { start.arrive_and_wait(); closed = f.close(); });
        start.arrive_and_wait();
        retain.join(); advance.join(); stop.join();
        require(closed && !old.close() && !f.try_claim(old).valid());
        require(!(advanced && physical.valid()));
        const auto snapshot = f.resource_snapshot();
        require(snapshot.generation == (advanced ? 2u : 1u));
        require(snapshot.closed && snapshot.pending == 0);
        require(snapshot.executing == (physical.valid() ? 1u : 0u));
        require(snapshot.available + snapshot.executing == 2);
        require(snapshot.retirement_ready == !physical.valid());
        if (physical.valid()) require(physical.generation() == 1 && physical.close());
        require(f.retirement_ready() && !f.try_retain_external(snapshot.generation).valid());
    }
    std::cout << "FORGE_EXTERNAL_ADVANCE_STOP_PASS rounds=256\n";
}
static void held_execution_stop() {
    for (int round=0; round<128; ++round) {
        F f;
        auto ticket=f.register_continuation(1);
        auto external=f.try_retain_external(1);
        require(external.valid());
        std::barrier entered(2), release(2);
        std::thread worker([&] {
            auto execution=f.try_claim(ticket);
            require(execution.valid());
            entered.arrive_and_wait();
            release.arrive_and_wait();
            require(execution.close());
        });
        entered.arrive_and_wait();
        require(f.close());
        require(!f.retirement_ready() && !f.try_claim(ticket).valid());
        require(!f.try_retain_external(1).valid());
        auto snapshot=f.resource_snapshot();
        require(snapshot.closed && snapshot.pending==0 && snapshot.executing==2 && snapshot.available==0);
        require(external.close() && !f.retirement_ready());
        release.arrive_and_wait();
        worker.join();
        require(f.retirement_ready() && f.resource_snapshot().available==2);
    }
    std::cout<<"FORGE_HELD_EXECUTION_STOP_PASS rounds=128\n";
}
int main() {
    held_execution_stop();
    external_advance_close_race();
    F f;
    require(!f.try_retain_external(0).valid());
    auto t = f.register_continuation(1);
    auto a = f.try_retain_external(1);
    require(a.valid() && a.generation() == 1 && f.executing() == 1);
    require(!f.try_retain_external(1).valid());
    require(f.try_register_continuation(1).status == F::AdmissionStatus::capacity_exhausted);
    auto b = f.try_claim(t);
    require(b.valid() && f.executing() == 2 && f.pending_tickets() == 0);
    require(!f.try_claim(t).valid() && !f.advance(1));
    require(a.close() && !a.close() && f.executing() == 1);
    auto c = f.try_retain_external(1);
    require(c.valid() && f.executing() == 2 && f.close());
    require(!f.retirement_ready() && !f.try_retain_external(1).valid());
    require(b.close() && !f.retirement_ready());
    auto moved = std::move(c);
    require(!c.valid() && moved.valid() && moved.close());
    require(f.retirement_ready() && !moved.close());
    F generation;
    auto lease = generation.try_retain_external(1);
    require(lease.valid() && !generation.advance(1));
    require(lease.close() && generation.advance(1));
    require(!generation.try_retain_external(1).valid());
    auto fresh = generation.try_retain_external(2);
    require(fresh.valid() && fresh.close());
    F limit(std::numeric_limits<std::uint64_t>::max());
    auto max = limit.try_retain_external(std::numeric_limits<std::uint64_t>::max());
    require(max.valid() && max.close());
    require(limit.try_advance(std::numeric_limits<std::uint64_t>::max()) == F::AdvanceStatus::generation_exhausted);
    F::Execution orphan;
    {
        F owner;
        orphan = owner.try_retain_external(1);
        require(orphan.valid());
    }
    require(orphan.valid() && orphan.close() && !orphan.close());
    std::cout << "EXTERNAL_LEASE_DIRECTED_PASS cases=5\n";
}
