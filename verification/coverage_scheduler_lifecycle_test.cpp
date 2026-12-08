#include "runtime/ActorCooperativeScheduler.hpp"
#include <cstdlib>
#include <iostream>
#include <stdexcept>
using namespace oresforge::runtime;
using namespace oresforge::runtime::coverage_v1;
static void check(bool b) { if (!b) std::abort(); }
template<class F> static void denied(F f) {
    bool failed=false; try { f(); } catch (const std::exception&) { failed=true; }
    check(failed);
}
int main() {
    const auto before=ActorMemoryAggregateBudgetV1::process().reserved();
    CoverageActorCooperativeScheduler<5> s(3,{},Digest{1},Digest{2});
    const std::array<std::uint8_t,1> one{1};
    LifecycleHits out{71,72,73,74,75};
    int drops=0, calls=0;
    auto noop=[](auto&,auto,auto&){};
    denied([&]{s.spawn(1,128*1024,2048,noop,0,1);});
    auto graceful=s.spawn(1,128*1024,2048,[&](auto&,auto,auto&){++calls;});
    auto cancelled=s.spawn(2,128*1024,2048,[&](auto& d,auto,auto&){
        struct Guard {int& n; ~Guard(){++n;}} guard{drops};
        d.yield(); std::abort();
    });
    auto never=s.spawn(3,128*1024,2048,noop);
    s.send(never,one); s.stop_actor(3);
    s.send(graceful,one); s.close_actor(1);
    check(s.run_one() && calls==1);
    s.send(cancelled,one); check(s.run_one() && drops==0);
    s.stop_actor(2); check(s.run_one() && drops==1);
    auto fault=s.spawn(4,128*1024,2048,[](auto&,auto,auto&){throw std::runtime_error("test fault");});
    s.send(fault,one); denied([&]{s.run_one();});
    s.spawn(5,128*1024,2048,noop);
    s.stop_actor(5);
    check(s.live_actors()==0);
    denied([&]{s.spawn(6,128*1024,2048,noop);});
    check(s.coverage_snapshot(out)==Status::Pending && out==LifecycleHits{71,72,73,74,75});
    check(s.coverage_publish(out)==Status::Pending && out==LifecycleHits{71,72,73,74,75});
    s.freeze_coverage(); s.freeze_coverage();
    denied([&]{s.spawn(6,128*1024,2048,noop);});
    check(!s.coverage_failed());
    check(s.coverage_snapshot(out)==Status::Complete && out==LifecycleHits{3,1,1,1,5});
    check(s.coverage_snapshot(out)==Status::Complete && out==LifecycleHits{3,1,1,1,5});
    check(ActorMemoryAggregateBudgetV1::process().reserved()==before);
    check(s.coverage_publish(out)==Status::Complete && out==LifecycleHits{3,1,1,1,5});
    out={71,72,73,74,75};
    check(s.coverage_publish(out)==Status::Pending && out==LifecycleHits{71,72,73,74,75});
    check(s.coverage_snapshot(out)==Status::Complete && out==LifecycleHits{3,1,1,1,5});
    // Freeze with live actors, then retire them. Admission rejection does not
    // consume an incarnation or native quota; no receipt before quiescence.
    CoverageActorCooperativeScheduler<2> pending(2,{},Digest{1},Digest{3});
    auto active=pending.spawn(1,128*1024,2048,noop);
    pending.send(active,one); check(pending.run_one());
    pending.freeze_coverage();
    out={71,72,73,74,75};
    denied([&]{pending.spawn(2,128*1024,2048,noop);});
    check(pending.coverage_snapshot(out)==Status::Pending && out==LifecycleHits{71,72,73,74,75});
    check(pending.coverage_publish(out)==Status::Pending && out==LifecycleHits{71,72,73,74,75});
    pending.stop_all();
    check(pending.coverage_snapshot(out)==Status::Complete && out==LifecycleHits{1,1,1,0,1});
    check(ActorMemoryAggregateBudgetV1::process().reserved()==before);
    // Cancellation that faults during cleanup must still retire all siblings.
    CoverageActorCooperativeScheduler<3> shutdown(3,{},Digest{1},Digest{4});
    int cleanup=0;
    auto bad=shutdown.spawn(1,128*1024,2048,[&](auto& d,auto,auto&){
        struct Guard {int& n; ~Guard(){++n;}} guard{cleanup};
        try { d.yield(); } catch (const ActorStackDomain::Cancelled&) {
            throw std::runtime_error("cleanup fault");
        }
    });
    auto good=shutdown.spawn(2,128*1024,2048,[&](auto& d,auto,auto&){
        struct Guard {int& n; ~Guard(){++n;}} guard{cleanup};
        d.yield();
    });
    shutdown.spawn(3,128*1024,2048,noop);
    shutdown.send(bad,one); shutdown.send(good,one);
    check(shutdown.run_ready(2)==2 && cleanup==0);
    shutdown.freeze_coverage();
    std::thread foreign([&]{
        denied([&]{shutdown.freeze_coverage();});
        LifecycleHits foreign_out{71,72,73,74,75};
        denied([&]{(void)shutdown.coverage_snapshot(foreign_out);});
        check(foreign_out==LifecycleHits{71,72,73,74,75});
    });
    foreign.join();
    denied([&]{shutdown.stop_all();});
    check(cleanup==2 && shutdown.live_actors()==0);
    check(shutdown.coverage_failed());
    out={71,72,73,74,75};
    check(shutdown.coverage_snapshot(out)==Status::Pending && out==LifecycleHits{71,72,73,74,75});
    check(shutdown.coverage_snapshot(out)==Status::Pending && out==LifecycleHits{71,72,73,74,75});
    check(ActorMemoryAggregateBudgetV1::process().reserved()==before);
    check(shutdown.coverage_publish(out)==Status::Pending && out==LifecycleHits{71,72,73,74,75});
    // Legacy disabled specialization retains ordinary scheduler behavior.
    ActorCooperativeScheduler ordinary(1);
    int ordinary_calls=0;
    auto ref=ordinary.spawn(1,128*1024,2048,[&](auto&,auto,auto&){++ordinary_calls;});
    ordinary.send(ref,one); ordinary.close_actor(1);
    check(ordinary.run_one() && ordinary_calls==1 && ordinary.live_actors()==0);
    check(ActorMemoryAggregateBudgetV1::process().reserved()==before);
    std::cout<<"scheduler coverage lifecycle: graceful, cancel, fault, never-started, failed spawn, freeze and quota passed\n";
}
