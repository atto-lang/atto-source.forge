#include "atto/proxy_receipt_gate_v1.hpp"
#include <cassert>
#include <thread>
#include <barrier>
#include <type_traits>
#include <cstdio>

using namespace atto::ipc;
static_assert(!std::is_copy_constructible_v<proxy_receipt_gate>);
static void terminal_races(const receipt_identity& id) {
    for (int i=0; i<256; ++i) {
        proxy_receipt_gate g{id};
        assert(g.apply_verified(id,receipt_event::admitted));
        assert(g.apply_verified(id,receipt_event::started));
        std::barrier start(3);
        bool processed=false, failed=false;
        std::thread a([&]{start.arrive_and_wait();processed=g.apply_verified(id,receipt_event::processed);});
        std::thread b([&]{start.arrive_and_wait();failed=g.apply_verified(id,receipt_event::failed);});
        start.arrive_and_wait();
        a.join(); b.join();
        auto s=g.snapshot();
        assert(processed!=failed);
        assert(s.stage==(processed?receipt_stage::processed:receipt_stage::started));
        assert(s.outcome==(failed?receipt_outcome::failed:receipt_outcome::pending));
        assert(g.apply_verified(id,receipt_event::durable_result)==processed);
    }
    std::puts("FORGE_RECEIPT_TERMINAL_RACES_PASS rounds=256");
}
int main() {
    const receipt_identity id{1, 11, 12, 13, 14, 17, 15, 16, 1};
    proxy_receipt_gate gate{id};
    assert(!gate.destination_admitted()); // proxy queue and socket write do not ACK
    assert(!gate.apply_verified(id, receipt_event::started));
    assert(!gate.apply_verified(id, receipt_event::processed));
    assert(!gate.apply_verified(id, receipt_event::durable_inbox));
    assert(!gate.apply_verified(id, receipt_event::durable_result));
    auto wrong = id;
    wrong.tenant++;
    assert(!gate.apply_verified(wrong, receipt_event::admitted));
    wrong = id; wrong.caller_incarnation++;
    assert(!gate.apply_verified(wrong, receipt_event::admitted));
    wrong = id; wrong.target_incarnation++;
    assert(!gate.apply_verified(wrong, receipt_event::admitted));
    wrong = id; wrong.association_generation++;
    assert(!gate.apply_verified(wrong, receipt_event::admitted));
    wrong = id; wrong.placement_epoch++;
    assert(!gate.apply_verified(wrong, receipt_event::admitted));
    wrong = id; wrong.attempt++;
    assert(!gate.apply_verified(wrong, receipt_event::admitted));
    wrong = id; wrong.protocol_major++;
    assert(!gate.apply_verified(wrong, receipt_event::admitted));
    assert(gate.apply_verified(id, receipt_event::admitted));
    assert(gate.destination_admitted());
    assert(!gate.apply_verified(id, receipt_event::durable_result));
    assert(gate.apply_verified(id, receipt_event::durable_inbox));
    assert(gate.durable_inbox() && gate.stage() == receipt_stage::admitted);
    assert(gate.apply_verified(id, receipt_event::started));
    assert(gate.apply_verified(id, receipt_event::admitted)); // late duplicate
    assert(gate.stage() == receipt_stage::started);
    assert(gate.apply_verified(id, receipt_event::processed));
    assert(gate.apply_verified(id, receipt_event::durable_result));
    assert(gate.durable_result());
    assert(!gate.apply_verified(id, receipt_event::failed));
    assert(!gate.apply_verified(id, receipt_event::indeterminate));
    proxy_receipt_gate dropped{id};
    assert(dropped.apply_verified(id, receipt_event::indeterminate));
    assert(dropped.outcome() == receipt_outcome::indeterminate);
    assert(!dropped.apply_verified(id, receipt_event::admitted)); // late ACK
    proxy_receipt_gate rejected{id};
    assert(rejected.apply_verified(id, receipt_event::rejected));
    assert(!rejected.destination_admitted());
    assert(!rejected.apply_verified(id, receipt_event::admitted));
    proxy_receipt_gate failed{id};
    assert(failed.apply_verified(id, receipt_event::admitted));
    assert(failed.apply_verified(id, receipt_event::failed));
    assert(!failed.apply_verified(id, receipt_event::processed));
    proxy_receipt_gate failclosed{{1, 0, 12, 13, 14, 17, 15, 16, 1}};
    assert(!failclosed.apply_verified({1, 0, 12, 13, 14, 17, 15, 16, 1},
                                     receipt_event::admitted));
    terminal_races(id);
    return 0;
}
