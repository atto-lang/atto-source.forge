#include "runtime/scalar_actor.hpp"
#include <cstdint>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <array>
#include <memory>

using Frames = oresforge::runtime::ActorFrameStack;
using Actor = oresforge::runtime::ScalarActor;
extern "C" void oresforge_actor_init(OresActorI64Heap*, std::uint64_t, std::uint64_t, Frames&);
extern "C" std::int64_t oresforge_actor_handle(OresActorI64Heap*, std::uint64_t, std::uint64_t, std::int64_t, Frames&);
static void require(bool ok) { if (!ok) throw std::runtime_error("stage0 guest assertion"); }
int main() {
    Actor a(1, 1, 2, oresforge_actor_init, oresforge_actor_handle);
    Actor b(1, 1, 2, oresforge_actor_init, oresforge_actor_handle);
    const auto ar = a.ref(), br = b.ref();
    require(a.try_send(br, 2) == Actor::Send::Foreign);
    require(a.try_send(ar, 2) == Actor::Send::Accepted);
    require(a.try_send(ar, 3) == Actor::Send::Accepted);
    require(a.try_send(ar, 4) == Actor::Send::Full);
    require(a.run_one().value == FIRST);
    require(b.try_send(br, 1) == Actor::Send::Accepted);
    require(b.run_one().value == PEER_FIRST);
    Actor::Result result{};
    std::thread carrier([&] { result = a.run_one(); });
    carrier.join();
    require(result.status == Actor::Turn::Executed && result.value == SECOND);
    require(a.try_send(ar, OVERFLOW_INPUT) == Actor::Send::Accepted);
    require(a.try_send(ar, 1) == Actor::Send::Accepted);
    bool overflow = false;
    try { (void)a.run_one(); } catch (const std::overflow_error&) { overflow = true; }
    require(overflow && a.done() && a.queued() == 0 && a.frame_stack().retired());
    require(a.try_send(ar, 1) == Actor::Send::Closed);
    require(b.try_send(br, 2) == Actor::Send::Accepted);
    b.stop();
    require(b.try_send(br, 1) == Actor::Send::Closed);
    require(b.run_one().value == PEER_SECOND);
    require(b.done() && b.frame_stack().retired());
    // Exact same generated initializer and receive body, with a small
    // actor-owned allowance. Initialization + two receives spend all three.
    Actor fuel(2, 1, 2, oresforge_actor_init, oresforge_actor_handle, 3);
    const auto fr = fuel.ref();
    require(fuel.try_send(fr, 2) == Actor::Send::Accepted);
    require(fuel.try_send(fr, 3) == Actor::Send::Accepted);
    require(fuel.run_one().value == FIRST);
    Actor::Result migrated{};
    std::thread next([&] { migrated = fuel.run_one(); });
    next.join();
    require(migrated.status == Actor::Turn::Executed && migrated.value == SECOND);
    require(fuel.try_send(fr, OVERFLOW_INPUT) == Actor::Send::Accepted);
    require(fuel.try_send(fr, 1) == Actor::Send::Accepted);
    bool exhausted = false;
    try { (void)fuel.run_one(); }
    catch (const std::runtime_error& ex) {
        require(std::string_view(ex.what()) == "logical guest fuel exhausted");
        exhausted = true;
    }
    // The overflow input proves the fuel guard fires before arithmetic.
    require(exhausted && fuel.done() && fuel.queued() == 0 && fuel.frame_stack().retired());
    require(fuel.try_send(fr, 1) == Actor::Send::Closed);
    std::puts("FORGE_EMITTED_ACTOR_FUEL_PASS");
    for(unsigned round=0;round<16;++round){
        std::array<std::unique_ptr<Actor>,3> cohort;
        for(auto& actor:cohort)actor=std::make_unique<Actor>(7,1,2,oresforge_actor_init,oresforge_actor_handle,3);
        const std::array refs{cohort[0]->ref(),cohort[1]->ref(),cohort[2]->ref()};
        for(unsigned i=0;i<3;++i){
            require(cohort[i]->try_send(refs[(i+1)%3],2)==Actor::Send::Foreign);
            require(cohort[i]->try_send(refs[i],2)==Actor::Send::Accepted);
            require(cohort[i]->try_send(refs[i],3)==Actor::Send::Accepted);
        }
        std::array<Actor::Result,3> results{};
        std::array<std::thread,3> threads;
        for(unsigned i=0;i<3;++i)threads[i]=std::thread([&,i]{results[i]=cohort[i]->run_one();});
        for(auto& t:threads)t.join();
        for(auto result:results)require(result.status==Actor::Turn::Executed&&result.value==FIRST);
        for(unsigned i=0;i<3;++i){
            unsigned j=(i+round)%3;cohort[j]->stop();
            require(cohort[j]->try_send(refs[j],1)==Actor::Send::Closed);
            require(cohort[j]->run_one().value==SECOND);
            require(cohort[j]->done()&&cohort[j]->queued()==0&&cohort[j]->frame_stack().retired());
            cohort[j].reset();
            cohort[j]=std::make_unique<Actor>(7,1,2,oresforge_actor_init,oresforge_actor_handle,2);
            require(cohort[j]->try_send(refs[j],1)==Actor::Send::Foreign);
            const auto fresh=cohort[j]->ref();
            require(cohort[j]->try_send(fresh,1)==Actor::Send::Accepted);
            require(cohort[j]->run_one().value==PEER_FIRST);
            cohort[j]->stop();require(cohort[j]->done()&&cohort[j]->frame_stack().retired());
        }
    }
    std::puts("FORGE_COMPILED_COHORT_PASS actors=96 stale=48");
    std::puts("FORGE_STAGE0_NATIVE_GUEST=PASS");
}
