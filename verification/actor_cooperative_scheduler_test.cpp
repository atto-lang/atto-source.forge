#include "runtime/ActorCooperativeScheduler.hpp"
#include "compiler/ir.hpp"
#include "compiler/frontend.hpp"
#include "runtime/ActorScalarPlan.hpp"
#include <array>
#include <cstdio>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string_view>
#include <stdexcept>
#include <thread>
#include <vector>
using namespace oresforge::runtime;

template<class F> void rejected(F&& f) {
  bool failed = false;
  try { f(); } catch(const std::exception&) { failed = true; }
  assert(failed);
}
int main() {
  // Opt-in common physical gate across two real scheduler views.
  {
    using namespace std::chrono_literals;
    using Pump=oreslang::runtime::OwnerCompletionPump<2>;
    using Result=ActorCooperativeScheduler::DispatchResult;
    auto root=oreslang::runtime::SharedSpaceGate::create_root_on_owner();
    auto& budget=ActorMemoryAggregateBudgetV1::process();
    ActorCooperativeScheduler first(2,{}, {}, {},budget,root);
    ActorCooperativeScheduler second(2,{}, {}, {},budget,root);
    assert(root.participants()==2&&!root.seal());
    rejected([&]{ActorCooperativeScheduler invalid(0,{}, {}, {},budget,root);});
    assert(root.participants()==2);
    unsigned actors=0,completions=0;
    const std::array<std::uint8_t,1> msg{1};
    auto ref=second.spawn(1,128*1024,2048,[&](auto&,auto,auto&){++actors;});
    second.send(ref,msg);
    rejected([&]{second.retire_shared_space();});
    assert(!root.seal());
    Pump p,q;
    auto t=p.reserve(),u=q.reserve();assert(t&&u);
    assert(p.complete(*t,7)&&q.complete(*u,8));
    rejected([&]{second.run_one_or_completion(q,1ms,[](auto){});});
    assert(second.queued_turns()==1&&actors==0);
    assert(first.run_one_or_completion(p,0ms,[&](auto v){
      assert(v==7);++completions;
      rejected([&]{second.run_one();});
      rejected([&]{second.run_one_or_completion(q,0ms,[](auto){assert(false);});});
      rejected([&]{second.stop_all();});
      rejected([&]{first.retire_shared_space();});
      assert(second.queued_turns()==1&&second.live_actors()==1&&actors==0);
    })==Result::Completion);
    assert(second.run_one_or_completion(q,0ms,[&](auto v){assert(v==8);++completions;})==Result::Completion);
    assert(second.run_one()&&actors==1&&completions==2);
    auto f=p.reserve();assert(f&&p.complete(*f,9));
    rejected([&]{first.run_one_or_completion(p,0ms,[](auto){throw std::runtime_error("shared callback fault");});});
    second.send(ref,msg);assert(second.run_one()&&actors==2);
    first.stop_all();second.stop_all();assert(second.live_actors()==0);
    assert(!root.seal());
    first.retire_shared_space();assert(root.participants()==1&&!root.seal());
    rejected([&]{first.spawn(1,128*1024,2048,[](auto&,auto,auto&){});});
    second.retire_shared_space();assert(root.participants()==0&&root.seal());
    rejected([&]{first.run_one();});
    rejected([&]{ActorCooperativeScheduler closed(1,{}, {}, {},budget,root);});
  }
  // An empty scheduler may outlive its creating host thread, but a
  // replacement carrier must not inherit dispatch authority.
  {
    std::unique_ptr<ActorCooperativeScheduler> orphan;
    std::thread creator([&]{orphan=std::make_unique<ActorCooperativeScheduler>(1);assert(orphan->live_actors()==0);});
    creator.join();
    for(unsigned i=0;i<64;++i){
      std::thread replacement([&]{rejected([&]{orphan->run_one();});rejected([&]{(void)orphan->live_actors();});});
      replacement.join();
    }
    // No actor stacks were created; destruction here retires no stack.
  }
  // Actual cooperative scheduler + completion pump: alternation, owner
  // rejection, callback-to-mailbox handoff and unwind release.
  {
    using Pump=oreslang::runtime::OwnerCompletionPump<2>;
    using Result=ActorCooperativeScheduler::DispatchResult;
    using namespace std::chrono_literals;
    ActorCooperativeScheduler s(1);
    Pump pump;
    std::vector<int> trace;
    const std::array<std::uint8_t,1> initial{1};
    auto ref=s.spawn(1,128*1024,2048,[&](auto&,auto msg,auto&){
      assert(msg.size()==1);trace.push_back(msg[0]);
      rejected([&]{s.run_one_or_completion(pump,0ms,[](auto){});});
    });
    s.send(ref,initial);
    auto a=pump.reserve(),b=pump.reserve();assert(a&&b);
    std::thread producer([&]{assert(pump.complete(*a,2));assert(pump.complete(*b,3));});
    producer.join();
    auto consume=[&](std::uint64_t value){
      trace.push_back(static_cast<int>(100+value));
      rejected([&]{s.run_one();});
      rejected([&]{s.run_one_or_completion(pump,0ms,[](auto){});});
      const std::array<std::uint8_t,1> msg{static_cast<std::uint8_t>(value)};
      s.send(ref,msg);
    };
    assert(s.run_one_or_completion(pump,0ms,consume)==Result::Completion);
    assert(s.run_one_or_completion(pump,0ms,consume)==Result::Actor);
    assert(s.run_one_or_completion(pump,0ms,consume)==Result::Completion);
    assert(s.run_one_or_completion(pump,0ms,consume)==Result::Actor);
    assert(s.run_one_or_completion(pump,0ms,consume)==Result::Actor);
    assert((trace==std::vector<int>{102,1,103,2,3}));
    assert(s.run_one_or_completion(pump,0ms,consume)==Result::Idle);
    // A foreign or externally active pump must be denied before an
    // actor-first decision can mutate the actual runnable queue.
    s.send(ref,initial);
    auto pref=pump.reserve();assert(pref);assert(pump.complete(*pref,5));
    assert(s.run_one_or_completion(pump,0ms,[](auto v){assert(v==5);})==Result::Completion);
    const auto before=s.queued_turns();assert(before==1);
    std::unique_ptr<Pump> foreign_pump;
    std::thread foreign_owner([&]{foreign_pump=std::make_unique<Pump>();});foreign_owner.join();
    rejected([&]{s.run_one_or_completion(*foreign_pump,0ms,consume);});
    assert(s.queued_turns()==before);
    auto external=pump.reserve();assert(external);assert(pump.complete(*external,6));
    assert(pump.run_one(0ms,[&](auto v){
      assert(v==6);rejected([&]{s.run_one_or_completion(pump,0ms,consume);});
      assert(s.queued_turns()==before);
    })==Pump::Result::ran);
    assert(s.run_one_or_completion(pump,0ms,consume)==Result::Actor);
    auto c=pump.reserve();assert(c);
    std::thread foreign([&]{rejected([&]{s.run_one_or_completion(pump,0ms,consume);});});
    foreign.join();
    std::thread wake([&]{assert(pump.complete(*c,4));});
    rejected([&]{s.run_one_or_completion(pump,2s,[](auto){throw std::runtime_error("completion fault");});});
    wake.join();
    auto d=pump.reserve(),e=pump.reserve();assert(d&&e);
    assert(pump.cancel(*d));assert(pump.cancel(*e));
    pump.seal();
    assert(s.run_one_or_completion(pump,0ms,consume)==Result::PumpDrained);
    assert(s.live_actors()==1);s.stop_all();
    assert(s.live_actors()==0);
  }
  // Native actor stack + heap reservations share the process-wide aggregate
  // ledger already used by ActorIncarnationMemoryV1 on current Forge main.
  auto& process_budget = ActorMemoryAggregateBudgetV1::process();
  const auto baseline_reserved = process_budget.reserved();
  {
    ActorStackDomain counted(800, 128*1024, 4096);
    assert(process_budget.reserved() > baseline_reserved);
    counted.stop();
    assert(process_budget.reserved() == baseline_reserved);
  }
  assert(process_budget.reserved() == baseline_reserved);
  // Exhaust through actual charged domains, never expose raw ledger mutators.
  {
    std::vector<std::unique_ptr<ActorStackDomain>> held;
    for (std::uint64_t id=1000;;++id) {
      try { held.push_back(std::make_unique<ActorStackDomain>(id,8*1024*1024,16*1024*1024)); }
      catch(const std::length_error&) { break; }
    }
    assert(!held.empty());
    const auto remaining=process_budget.limit()-process_budget.reserved();
    assert(remaining<24*1024*1024+2*static_cast<std::size_t>(::sysconf(_SC_PAGESIZE)));
  }
  assert(process_budget.reserved() == baseline_reserved);
  // A scope ledger covers the exact rounded stack mapping (including guards)
  // and heap payload, in addition to the process ledger. Parking is not a refund.
  {
    const auto reported_page = ::sysconf(_SC_PAGESIZE);
    assert(reported_page > 0);
    const auto page = static_cast<std::size_t>(reported_page);
    const std::size_t requested = 128*1024 + 1, heap = 2048;
    const std::size_t charge = ((requested + page - 1)/page)*page + 2*page + heap;
    ActorMemoryAggregateBudgetV1 scope(charge);
    ActorCooperativeScheduler first(2, {}, {}, {}, scope);
    ActorCooperativeScheduler second(2, {}, {}, {}, scope);
    unsigned cleanup = 0;
    const std::array<std::uint8_t,1> data{1};
    auto ref = first.spawn(1,requested,heap,[&](auto& d,auto,auto&){
      struct Guard {
        ActorMemoryAggregateBudgetV1& budget;
        std::size_t expected;
        unsigned& cleanup;
        ~Guard(){ assert(budget.reserved()==expected); ++cleanup; }
      } guard{scope,charge,cleanup};
      d.yield();
    });
    assert(scope.reserved()==charge && process_budget.reserved()==baseline_reserved+charge);
    rejected([&]{second.spawn(1,requested,heap,[](auto&,auto,auto&){});});
    assert(scope.reserved()==charge && process_budget.reserved()==baseline_reserved+charge);
    first.send(ref,data);
    assert(first.run_one() && cleanup==0 && scope.reserved()==charge);
    first.stop_actor(1);
    assert(scope.reserved()==charge && process_budget.reserved()==baseline_reserved+charge);
    assert(first.run_one() && cleanup==1 && first.live_actors()==0);
    assert(scope.reserved()==0 && process_budget.reserved()==baseline_reserved);
    // Failure after successful reservation must refund both ledgers.
    rejected([&]{second.spawn(1,requested,heap,[](auto&,auto,auto&){},0,10);});
    assert(scope.reserved()==0 && process_budget.reserved()==baseline_reserved);
    second.spawn(1,requested,heap,[](auto&,auto,auto&){});
    assert(scope.reserved()==charge && process_budget.reserved()==baseline_reserved+charge);
    second.stop_actor(1);
    assert(scope.reserved()==0 && process_budget.reserved()==baseline_reserved);
  }
  ActorCooperativeScheduler s(2);
  std::vector<int> order;
  ActorHeapHandle a_slot, b_slot;
  const auto a = s.spawn(1,128*1024,4096,
    [&](ActorStackDomain& d,std::span<const std::uint8_t> data,
        std::uint64_t& processed) {
      assert(d.actor_id()==1);
#if !ORESFORGE_ACTOR_ASAN
      assert(d.contains_stack_address(&processed));
#endif
      assert(data.size()==1);
      assert(processed<=1);
      order.push_back(100+data[0]);
      if (processed==0) {
        a_slot=d.allocate(sizeof(std::uint64_t));
        const std::uint64_t value=41;
        d.write(a_slot,0,&value,sizeof(value));
        rejected([&]{s.run_one();});
      } else {
        std::uint64_t value=0;
        d.read(a_slot,0,&value,sizeof(value));
        assert(value==41);
        rejected([&]{d.read(b_slot,0,&value,sizeof(value));});
      }
    },2,4);
  const auto b = s.spawn(2,128*1024,4096,
    [&](ActorStackDomain& d,std::span<const std::uint8_t> data,
        std::uint64_t& processed) {
      assert(d.actor_id()==2);
#if !ORESFORGE_ACTOR_ASAN
      assert(d.contains_stack_address(&processed));
#endif
      assert(processed==0);
      order.push_back(200+data[0]);
      b_slot=d.allocate(1);
      std::uint8_t value=17;
      d.write(b_slot,0,&value,1);
      rejected([&]{d.write(a_slot,0,&value,1);});
    });
  const std::array<std::uint8_t,1> one{1}, two{2}, three{3};
  s.send(a,one);s.send(a,two);s.send(b,three);
  assert(s.queued_turns()==2);
  assert(s.run_ready(1)==1);
  assert(s.queued_turns()==2);
  assert(s.run_ready(1)==1);
  assert(s.run_ready(1)==1);
  assert((order==std::vector<int>{101,203,102}));
  assert(s.run_ready(1)==0);
  s.stop_actor(1);
  rejected([&]{s.send(a,one);});
  assert(s.run_ready(1)==1);
  assert(s.live_actors()==1);
  rejected([&]{s.spawn(1,128*1024,4096,[](auto&,auto,auto&){});});
  s.stop_all();
  assert(s.live_actors()==0);
  rejected([&]{s.send(b,one);});
  rejected([&]{s.run_ready(0);});
  std::thread foreign([&]{rejected([&]{s.run_ready(1);});});
  foreign.join();

  // Stackful suspension preserves stack-local RAII objects, and cancellation
  // unwinds them before any native stack can be scrubbed and unmapped.
  ActorStackDomain task(900,128*1024,2048);
  int cleanup=0;
  auto state=task.start_task([&](ActorStackDomain& d) {
    struct Guard {int& n; ~Guard() {++n;}} guard{cleanup};
    std::uint64_t local=55;
#if !ORESFORGE_ACTOR_ASAN
    assert(d.contains_stack_address(&local));
#endif
    d.yield();
    assert(local==55);
  });
  assert(state==ActorStackDomain::TaskState::Suspended);
  rejected([&]{task.stop();});
  task.request_cancel();
  bool cancelled=false;
  try { (void)task.resume_task(); }
  catch(const ActorStackDomain::Cancelled&) {cancelled=true;}
  assert(cancelled && cleanup==1);
  assert(task.task_state()==ActorStackDomain::TaskState::Finished);
  task.stop();

  // An old cancelled continuation cannot affect a replacement stack domain
  // of the same logical actor ID. Host-only; no guest continuation ABI claim.
  {
    const auto before = process_budget.reserved();
    ActorStackDomain old_domain(902,128*1024,2048);
    ActorHeapHandle old_handle;
    int old_phases=0, old_drops=0, new_phases=0, new_drops=0;
    assert(old_domain.start_task([&](ActorStackDomain& d) {
      struct Guard {int& n; ~Guard(){++n;}} guard{old_drops};
      old_handle=d.allocate(1);
      ++old_phases;
      d.yield();
      ++old_phases;
    })==ActorStackDomain::TaskState::Suspended);
    old_domain.request_cancel();
    bool old_cancelled=false;
    try { (void)old_domain.resume_task(); }
    catch(const ActorStackDomain::Cancelled&) {old_cancelled=true;}
    assert(old_cancelled && old_phases==1 && old_drops==1);
    old_domain.stop();
    assert(process_budget.reserved()==before);
    ActorStackDomain replacement(902,128*1024,2048);
    assert(replacement.start_task([&](ActorStackDomain& d) {
      struct Guard {int& n; ~Guard(){++n;}} guard{new_drops};
      const auto current=d.allocate(1);
      const std::uint8_t value=42;
      d.write(current,0,&value,1);
      std::uint8_t observed=0;
      rejected([&]{d.read(old_handle,0,&observed,1);});
      ++new_phases;
      d.yield();
      d.read(current,0,&observed,1);
      assert(observed==42);
      ++new_phases;
    })==ActorStackDomain::TaskState::Suspended);
    rejected([&]{old_domain.resume_task();});
    rejected([&]{old_domain.request_cancel();});
    assert(old_phases==1 && old_drops==1 && new_phases==1 && new_drops==0);
    assert(replacement.task_state()==ActorStackDomain::TaskState::Suspended);
    assert(replacement.resume_task()==ActorStackDomain::TaskState::Finished);
    assert(new_phases==2 && new_drops==1);
    replacement.stop();
    assert(process_budget.reserved()==before);
  }

  // Direct turn callbacks cannot misuse the suspension-only entrypoint.
  ActorStackDomain one_shot(901,128*1024,1024);
  one_shot.run_turn([&](auto& d){rejected([&]{d.yield();});});
  one_shot.stop();

  // Bounded mailbox admission, invalid actor budgets, and stopped ingress.
  ActorCooperativeScheduler tiny(1);
  const auto full=tiny.spawn(3,128*1024,2048,[](auto&,auto,auto&) {},1,1);
  tiny.send(full,one);
  rejected([&]{tiny.send(full,two);});
  rejected([&]{tiny.spawn(4,128*1024,2048,[](auto&,auto,auto&) {});});
  assert(tiny.run_ready(1)==1);
  tiny.stop_all();
  rejected([&]{tiny.send(full,one);});

  // Graceful close drains all previously accepted DATA in FIFO order, then
  // retires the actor without discarding callbacks. A repeated close remains
  // idempotent while its incarnation is still live.
  ActorCooperativeScheduler graceful(2);
  std::vector<int> drained;
  const auto draining=graceful.spawn(32,128*1024,2048,
    [&](auto&,std::span<const std::uint8_t> data,auto&) {
      assert(data.size()==1);
      drained.push_back(static_cast<int>(data[0]));
    },3,3);
  graceful.send(draining,one);
  graceful.send(draining,two);
  graceful.close_actor(32);
  graceful.close_actor(32);
  rejected([&]{graceful.send(draining,three);});
  assert(graceful.run_ready(1)==1);
  assert(graceful.live_actors()==1);
  assert(graceful.run_ready(1)==1);
  assert((drained==std::vector<int>{1,2}));
  assert(graceful.live_actors()==0);
  rejected([&]{graceful.close_actor(32);});
  rejected([&]{graceful.send(draining,one);});
  graceful.stop_all();

  // Closing ingress inside an active actor callback must not leave a stale
  // ready-ring entry after the last accepted message is drained.
  ActorCooperativeScheduler self_closing(1);
  int self_calls=0;
  const auto self=self_closing.spawn(37,128*1024,2048,
    [&](auto&,auto,auto&) {
      ++self_calls;
      if (self_calls==1) self_closing.close_actor(37);
    },2,2);
  self_closing.send(self,one);
  self_closing.send(self,two);
  assert(self_closing.run_ready(1)==1);
  assert(self_closing.run_ready(1)==1);
  assert(self_closing.live_actors()==0 && self_calls==2);
  assert(self_closing.queued_turns()==0);
  assert(self_closing.run_ready(1)==0);

  // STOP is not graceful close: accepted DATA is erased immediately and
  // must not call a handler, even if graceful drain was already requested.
  ActorCooperativeScheduler aborted(1);
  int discarded=0;
  const auto aborting=aborted.spawn(41,128*1024,2048,
    [&](auto&,auto,auto&){++discarded;},2,2);
  aborted.send(aborting,one);
  aborted.send(aborting,two);
  aborted.close_actor(41);
  aborted.stop_actor(41);
  assert(aborted.run_ready(1)==0);
  assert(aborted.live_actors()==0 && discarded==0);
  rejected([&]{aborted.send(aborting,three);});

  // Graceful close before first execution with an empty mailbox runs no
  // handler but does quiesce and scrub the native actor domain.
  ActorCooperativeScheduler empty_close(1);
  int empty_calls=0;
  const auto idle=empty_close.spawn(45,128*1024,2048,
    [&](auto&,auto,auto&){++empty_calls;});
  empty_close.close_actor(45);
  rejected([&]{empty_close.send(idle,one);});
  assert(empty_close.run_ready(1)==1);
  assert(empty_close.live_actors()==0 && empty_calls==0);

  // Authority is opaque: matching actor ids from another scheduler do not
  // confer access to a different mailbox incarnation.
  ActorCooperativeScheduler foreign_scheduler(1);
  const auto separate=foreign_scheduler.spawn(2,128*1024,2048,
    [](auto&,auto,auto&){});
  rejected([&]{foreign_scheduler.send(b,one);});
  foreign_scheduler.send(separate,one);
  assert(foreign_scheduler.run_ready(1)==1);
  foreign_scheduler.stop_all();

  // Handler fault seals the actor; retained mail is erased and no turn may
  // be resumed after stack retirement.
  ActorCooperativeScheduler faults(2);
  auto bad=faults.spawn(71,128*1024,2048,
    [](auto&,auto,auto&)->void{throw std::runtime_error("guest callback fault");});
  faults.send(bad,one);
  rejected([&]{faults.run_ready(1);});
  assert(faults.live_actors()==0);
  rejected([&]{faults.send(bad,one);});

  // STOP before first scheduling never executes a user's callback.
  int never_called=0;
  auto stopped=faults.spawn(72,128*1024,2048,
    [&](auto&,auto,auto&){++never_called;});
  faults.send(stopped,one);
  faults.stop_actor(72);
  assert(never_called==0);
  assert(faults.queued_turns()==0);
  assert(faults.run_ready(1)==0);
  faults.stop_all();

  rejected([&]{ActorCooperativeScheduler invalid(0);});
  rejected([&]{ActorCooperativeScheduler invalid(65537);});

  // Actor Scheduling V1: this native stackful implementation is confined to
  // its original carrier and never creates an elastic shared worker pool.
  // Distinguish a real fixed-one pinned host profile from unsupported policy.
  ActorCooperativeScheduler pinned(1, ActorSchedulingPolicyV1{
    1, ActorCarrierAffinityV1::Pinned,
    ActorCarrierDomainV1::TrustedSingleCarrier
  });
  assert(pinned.live_actors() == 0);
  rejected([&]{ ActorCooperativeScheduler invalid(1, ActorSchedulingPolicyV1{
    0, ActorCarrierAffinityV1::Pinned,
    ActorCarrierDomainV1::TrustedSingleCarrier
  }); });
  rejected([&]{ ActorCooperativeScheduler invalid(1, ActorSchedulingPolicyV1{
    2, ActorCarrierAffinityV1::Pinned,
    ActorCarrierDomainV1::TrustedSingleCarrier
  }); });
  rejected([&]{ ActorCooperativeScheduler invalid(1, ActorSchedulingPolicyV1{
    ActorSchedulingPolicyV1::PoolSize, ActorCarrierAffinityV1::Pinned,
    ActorCarrierDomainV1::TrustedSingleCarrier
  }); });
  rejected([&]{ ActorCooperativeScheduler invalid(1, ActorSchedulingPolicyV1{
    1, ActorCarrierAffinityV1::Sticky,
    ActorCarrierDomainV1::TrustedSingleCarrier
  }); });
  rejected([&]{ ActorCooperativeScheduler invalid(1, ActorSchedulingPolicyV1{
    1, ActorCarrierAffinityV1::Pinned,
    ActorCarrierDomainV1::Untrusted
  }); });
  rejected([&]{ ActorCooperativeScheduler invalid(1, ActorSchedulingPolicyV1{
    1, ActorCarrierAffinityV1::Dedicated,
    ActorCarrierDomainV1::TrustedSingleCarrier
  }); });

  // Constructor rejection after stack mapping refunds aggregate native quota.
  {
    ActorCooperativeScheduler invalid_mailbox(1);
    const auto before = process_budget.reserved();
    rejected([&]{invalid_mailbox.spawn(100,128*1024,2048,
      [](auto&,auto,auto&) {},0,10);});
    assert(process_budget.reserved()==before);
  }
  // Explicit handler yield with no pending mail must keep the continuation ready.
  {
    ActorCooperativeScheduler yielded(1);
    int phases=0, drops=0;
    auto ref=yielded.spawn(400,128*1024,2048,[&](auto& d,auto,auto&){
      struct Guard {int& n; ~Guard(){++n;}} guard{drops};
      ++phases; d.yield(); ++phases;
    });
    yielded.send(ref,one);
    assert(yielded.run_ready(1)==1 && phases==1 && drops==0);
    assert(yielded.queued_turns()==1);
    assert(yielded.run_ready(1)==1 && phases==2 && drops==1);
    assert(yielded.queued_turns()==0);
    yielded.stop_all();
  }
  // STOP cancels a yielded handler and unwinds before releasing its stack.
  {
    ActorCooperativeScheduler yielded(1);
    int phases=0, drops=0;
    auto ref=yielded.spawn(401,128*1024,2048,[&](auto& d,auto,auto&){
      struct Guard {int& n; ~Guard(){++n;}} guard{drops};
      ++phases; d.yield(); ++phases;
    });
    yielded.send(ref,one); assert(yielded.run_one());
    yielded.stop_actor(401); assert(yielded.run_one());
    assert(phases==1 && drops==1 && yielded.live_actors()==0);
  }
  // Constant-size retired identity history, transactional failed admission.
  {
    ActorCooperativeScheduler bounded(1);
    const auto before=process_budget.reserved();
    const auto stale=bounded.spawn(100,128*1024,2048,[](auto&,auto,auto&){});
    bounded.stop_actor(100);
    rejected([&]{bounded.spawn(99,128*1024,2048,[](auto&,auto,auto&){});});
    rejected([&]{bounded.spawn(100,128*1024,2048,[](auto&,auto,auto&){});});
    rejected([&]{bounded.spawn(102,128*1024,2048,[](auto&,auto,auto&){},0,1);});
    for(std::uint64_t id=101;id<101+10000;++id) {
      const auto fresh=bounded.spawn(id,128*1024,2048,[](auto&,auto,auto&){});
      rejected([&]{bounded.send(stale,one);});
      rejected([&]{bounded.stop_actor(100);});
      bounded.send(fresh,one);
      bounded.stop_actor(id);
      assert(bounded.live_actors()==0 && bounded.queued_turns()==0);
      assert(process_budget.reserved()==before);
    }
    const auto max=std::numeric_limits<std::uint64_t>::max();
    bounded.spawn(max,128*1024,2048,[](auto&,auto,auto&){});
    bounded.stop_actor(max);
    rejected([&]{bounded.spawn(max,128*1024,2048,[](auto&,auto,auto&){});});
    rejected([&]{bounded.spawn(1,128*1024,2048,[](auto&,auto,auto&){});});
    assert(process_budget.reserved()==before);
  }
  // Self-STOP must latch cancellation even before the handler first yields.
  {
    ActorCooperativeScheduler self_stop(1);
    int phases=0,drops=0;
    auto ref=self_stop.spawn(500,128*1024,2048,[&](auto& d,auto,auto&){
      struct Guard {int& n; ~Guard(){++n;}} guard{drops};
      ++phases;
      self_stop.stop_actor(500);
      d.yield();
      ++phases;
    });
    self_stop.send(ref,one);
    assert(self_stop.run_one() && phases==1 && drops==0);
    assert(self_stop.queued_turns()==1);
    rejected([&]{self_stop.send(ref,one);});
    assert(self_stop.run_one() && phases==1 && drops==1);
    assert(self_stop.live_actors()==0 && self_stop.queued_turns()==0);
  }
  // A fault during cancellation must not abandon a sibling's live stack.
  {
    ActorCooperativeScheduler shutdown(3);
    int drops=0;
    auto bad=shutdown.spawn(501,128*1024,2048,[&](auto& d,auto,auto&){
      struct Guard {int& n; ~Guard(){++n;}} guard{drops};
      try { d.yield(); } catch(const ActorStackDomain::Cancelled&) {
        throw std::runtime_error("shutdown handler fault");
      }
    });
    auto good=shutdown.spawn(502,128*1024,2048,[&](auto& d,auto,auto&){
      struct Guard {int& n; ~Guard(){++n;}} guard{drops};
      d.yield();
    });
    auto idle=shutdown.spawn(503,128*1024,2048,[](auto&,auto,auto&){});
    shutdown.send(bad,one); shutdown.send(good,one); shutdown.send(idle,one);
    assert(shutdown.run_ready(2)==2);
    bool fault=false;
    try { shutdown.stop_all(); }
    catch(const std::runtime_error& e) { fault=std::string_view(e.what())=="shutdown handler fault"; }
    assert(fault && drops==2 && shutdown.live_actors()==0 && shutdown.queued_turns()==0);
    shutdown.stop_all();
  }
  // A verified IR workload executes on the guarded stack with a hard
  // dispatch budget and lifetime fuel; a sibling gets its own ready turn.
  {
    oresforge::Program program;
    for(unsigned i=0;i<640;++i)
      program.instructions.push_back({oresforge::Op::Constant,42,-1,-1});
    program.instructions.push_back({oresforge::Op::Return,0,639,-1});
    ActorCooperativeScheduler metered(2);
    unsigned charged=0,polls=0, sibling=0;
    std::int64_t value=0;
    auto first=metered.spawn(600,128*1024,2048,[&](auto& d,auto,auto&){
      value=oresforge::interpret_precharged(program,{},[&]{
        if(d.charge_work()) ++polls;
        ++charged;
      });
    },2,8,641);
    auto second=metered.spawn(601,128*1024,2048,[&](auto&,auto,auto&){++sibling;});
    metered.send(first,one); metered.send(second,one);
    assert(metered.run_one() && charged==512 && polls==4 && value==0);
    assert(metered.run_one() && sibling==1 && charged==512);
    assert(metered.run_one() && charged==641 && polls==5 && value==42);
    // Lifetime fuel is not replenished by a new message or redispatch.
    metered.send(first,one);
    rejected([&]{metered.run_one();});
    assert(charged==641 && metered.live_actors()==1);
    metered.stop_all();
  }
  // Source parser -> verified scalar IR -> metered interpreter on a real
  // actor stack. This does not claim native AOT actor lowering.
  {
    const auto program=oresforge::parse_source("fnc main():int{return 40+2;}");
    ActorCooperativeScheduler metered(1);
    std::int64_t result=0;
    auto first=metered.spawn(602,128*1024,2048,[&](auto& d,auto,auto&){
      result=oresforge::interpret_precharged(program,{},[&]{(void)d.charge_work();});
    },2,8,program.instructions.size());
    metered.send(first,one);
    assert(metered.run_one() && result==42);
    metered.stop_all();
  }
  // A denied block is not charged, executed or allowed to cross STOP.
  {
    ActorCooperativeScheduler metered(1);
    unsigned charged=0,drops=0;
    auto first=metered.spawn(603,128*1024,2048,[&](auto& d,auto,auto&){
      struct Guard{unsigned& n;~Guard(){++n;}} guard{drops};
      for(unsigned i=0;i<4;++i){(void)d.charge_work(127);charged+=127;}
      (void)d.charge_work(5);charged+=5; // would exceed 512
    },2,8,600);
    metered.send(first,one);
    assert(metered.run_one() && charged==508 && drops==0);
    metered.stop_actor(603);
    assert(metered.run_one() && charged==508 && drops==1 && metered.live_actors()==0);
  }
  // Repeat source-derived execution in a heap exactly sized for workspace.
  {
    auto source=oresforge::parse_source("fnc main():int{return 40+2;}");
    oresforge::runtime::ActorScalarPlan plan(source);
    source.instructions.clear(); // the admitted plan owns its verified snapshot
    ActorCooperativeScheduler scheduler(1);
    std::uint64_t calls=0;
    auto ref=scheduler.spawn(700,128*1024,plan.workspace_bytes(),[&](auto& d,auto,auto&){
      assert(plan.execute(d)==42);
      ++calls;
      auto whole=d.allocate(plan.workspace_bytes());
      std::uint64_t zero=99;
      d.read(whole,0,&zero,sizeof(zero)); assert(zero==0);
      d.release(whole);
    },2,8,100000);
    for(unsigned i=0;i<10000;++i) {
      scheduler.send(ref,one);
      assert(scheduler.run_one());
    }
    assert(calls==10000); scheduler.stop_all();
  }
  // An admitted plan cannot observe mutable source IR or argument buffers
  // after a parked dispatch; STOP unwinds its workspace before retirement.
  {
    oresforge::Program source;
    source.parameter_count=1;
    source.instructions.push_back({oresforge::Op::Parameter,0,-1,-1});
    for(unsigned i=1;i<640;++i)
      source.instructions.push_back({oresforge::Op::Constant,42,-1,-1});
    source.instructions.push_back({oresforge::Op::Return,0,0,-1});
    oresforge::runtime::ActorScalarPlan plan(source);
    std::array<std::int64_t,1> args{42};
    ActorCooperativeScheduler scheduler(1);
    std::int64_t result=0;
    auto ref=scheduler.spawn(701,128*1024,plan.workspace_bytes(),[&](auto& d,auto,auto&){
      result=plan.execute(d,args);
    },2,8,1282);
    scheduler.send(ref,one);
    assert(scheduler.run_one() && result==0);
    source.instructions.clear(); args[0]=99;
    assert(scheduler.run_one() && result==42);
    scheduler.send(ref,one); assert(scheduler.run_one());
    scheduler.stop_actor(701); assert(scheduler.run_one());
    assert(scheduler.live_actors()==0 && result==42);
  }
  // Traps and capacity rejection release the workspace transactionally.
  {
    oresforge::Program bad;
    bad.instructions={{oresforge::Op::Constant,1,-1,-1},
      {oresforge::Op::Constant,0,-1,-1},{oresforge::Op::Div,0,0,1},
      {oresforge::Op::Return,0,2,-1}};
    oresforge::runtime::ActorScalarPlan trap(bad);
    auto ok=oresforge::parse_source("fnc main():int{return 42;}");
    oresforge::runtime::ActorScalarPlan good(ok);
    ActorCooperativeScheduler scheduler(1);
    bool completed=false;
    auto ref=scheduler.spawn(702,128*1024,trap.workspace_bytes(),[&](auto& d,auto,auto&){
      rejected([&]{(void)trap.execute(d);});
      assert(good.execute(d)==42);
      auto whole=d.allocate(trap.workspace_bytes());
      d.release(whole); completed=true;
    },2,8,100);
    scheduler.send(ref,one); assert(scheduler.run_one() && completed);
    scheduler.stop_all();
    ActorCooperativeScheduler small(1);
    auto tiny=small.spawn(703,128*1024,1,[&](auto& d,auto,auto&){
      rejected([&]{(void)good.execute(d);});
      // No fuel consumed by failed workspace admission.
      (void)d.charge_work(); completed=true;
    },2,8,1);
    completed=false; small.send(tiny,one);
    assert(small.run_one() && completed); small.stop_all();
  }
  // Real actor turn: precharge before repair, yield on full dispatch,
  // cancellation before retry cannot advance the physical scan.
  {
    using Store=oreslang::OwnedVersionedLeftRightSnapshotV1<std::uint64_t,2>;
    Store store(41);
    auto original=store.try_read(0);assert(original);
    assert(store.try_publish_if(*original,42)==Store::Publish::published);
    ActorCooperativeScheduler scheduler(1);
    unsigned reached=0;
    auto ref=scheduler.spawn(704,128*1024,2048,[&](auto& d,auto,auto&){
      for(unsigned i=0;i<4;++i)(void)d.charge_work(127);
      (void)d.charge_work(3); // 511 of 512, next weight 2 must park
      auto result=d.repair_metadata(store);
      assert(result==Store::BudgetStep::pending);
      ++reached;
    },2,8,600);
    scheduler.send(ref,one);assert(scheduler.run_one()&&reached==0);
    scheduler.stop_actor(704);
    assert(scheduler.run_one()&&reached==0&&scheduler.live_actors()==0);
    // If cancelled work had scanned slot 0, this would repair instead.
    assert(store.try_step_budgeted(1)==Store::BudgetStep::pending);
    auto other=scheduler.spawn(705,128*1024,2048,[&](auto& d,auto,auto&){
      assert(d.repair_metadata(store)==Store::BudgetStep::repaired);
      ++reached;
    },2,8,2);
    scheduler.send(other,one);assert(scheduler.run_one()&&reached==1);
    auto latest=store.try_read(0);assert(latest&&latest->value()==42);
    assert(store.try_publish_if(*latest,43)==Store::Publish::published);
    scheduler.stop_all();
    assert(store.try_step()==Store::Step::repaired);
    // Successful resumed dispatch, not just cancellation.
    assert(store.try_publish_if(*store.try_read(0),44)==Store::Publish::published);
    auto resumed=scheduler.spawn(706,128*1024,2048,[&](auto& d,auto,auto&){
      for(unsigned i=0;i<4;++i)(void)d.charge_work(127);
      (void)d.charge_work(3);
      assert(d.repair_metadata(store)==Store::BudgetStep::pending);
      ++reached;
    },2,8,600);
    scheduler.send(resumed,one);assert(scheduler.run_one()&&reached==1);
    assert(scheduler.run_one()&&reached==2);
    assert(store.try_step_budgeted(1)==Store::BudgetStep::repaired);
    scheduler.stop_all();
    std::puts("FORGE_METERED_REPAIR_PASS");
  }
  // Actual scheduler maintenance: round robin between two stores while
  // messages and completion dispatch remain live. No actor fuel bypass:
  // this is a separate fixed host allowance, never a guest callback.
  {
    using Store=oreslang::OwnedVersionedLeftRightSnapshotV1<std::uint64_t,2>;
    auto a=std::make_shared<Store>(0),b=std::make_shared<Store>(0);
    auto a0=a->try_read(0),b0=b->try_read(0);
    assert(a->try_publish_if(*a0,1)==Store::Publish::published);
    assert(b->try_publish_if(*b0,1)==Store::Publish::published);
    ActorCooperativeScheduler scheduler(1);
    scheduler.set_metadata_maintenance(0,a);
    scheduler.set_metadata_maintenance(3,b);
    rejected([&]{scheduler.set_metadata_maintenance(0,b);});
    rejected([&]{scheduler.set_metadata_maintenance(4,b);});
    rejected([&]{scheduler.retire_shared_space();});
    unsigned calls=0;
    auto ref=scheduler.spawn(707,128*1024,2048,[&](auto&,auto,auto&){
      ++calls;
      rejected([&]{scheduler.clear_metadata_maintenance(0);});
    });
    scheduler.send(ref,one);assert(scheduler.run_one()&&calls==1);
    assert(a->try_publish_if(*a->try_read(0),2)==Store::Publish::repair_pending);
    assert(b->try_publish_if(*b->try_read(0),2)==Store::Publish::repair_pending);
    using Pump=oreslang::runtime::OwnerCompletionPump<2>;
    Pump pump;auto ticket=pump.reserve();assert(ticket&&pump.complete(*ticket,9));
    assert(scheduler.run_one_or_completion(pump,std::chrono::milliseconds(0),[](auto v){assert(v==9);})==ActorCooperativeScheduler::DispatchResult::Completion);
    assert(b->try_publish_if(*b->try_read(0),2)==Store::Publish::repair_pending);
    scheduler.send(ref,one);assert(scheduler.run_one()&&calls==2);
    assert(a->try_publish_if(*a->try_read(0),2)==Store::Publish::published);
    assert(!scheduler.run_one()); // idle driver still services b
    assert(b->try_publish_if(*b->try_read(0),2)==Store::Publish::published);
    std::weak_ptr<Store> life=a;a.reset();assert(!life.expired());
    scheduler.clear_metadata_maintenance(0);assert(life.expired());
    scheduler.clear_metadata_maintenance(3);scheduler.stop_all();
    std::puts("FORGE_FAIR_METADATA_MAINTENANCE_PASS");
  }
  // All live actors must have retired their stack and heap reservations.
  assert(process_budget.reserved() == baseline_reserved);
  return 0;
}
