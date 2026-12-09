#include "runtime/ActorIncarnationOwnerV1.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string_view>
#include <vector>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <thread>

using namespace oresforge::runtime;

static void require(bool ok, const char* reason) {
  if (!ok) throw std::runtime_error(reason);
}
template <typename F> static void denied(F&& f, const char* reason) {
  try { f(); } catch (const std::exception&) { return; }
  throw std::runtime_error(reason);
}

// Real native owner instances and physical turns, not a scheduler/guest test.
static void simultaneous_owner_failures() {
  constexpr std::size_t count = 64;
  constexpr std::size_t credits = 320;
  const auto baseline = ActorMemoryAggregateBudgetV1::process().reserved();
  ActorMemoryAggregateBudgetV1 budget((count + 1) * credits);
  std::vector<std::unique_ptr<ActorIncarnationOwnerV1>> owners;
  std::vector<ActorRef> refs;
  std::vector<std::thread> workers;
  std::array<std::exception_ptr,count> errors{};
  std::mutex mutex;
  std::condition_variable cv;
  std::size_t entered = 0;
  bool release = false;
  auto join = [&] {
    { std::lock_guard lock(mutex); release = true; }
    cv.notify_all();
    for (auto& worker : workers) if (worker.joinable()) worker.join();
  };
  ActorIncarnationOwnerV1 sibling(9900, budget, 256, 64, 4, 2);
  const auto sibling_ref = sibling.ref();
  try {
    for (std::size_t i = 0; i < count; ++i) {
      owners.push_back(std::make_unique<ActorIncarnationOwnerV1>(
          9901 + i, budget, 256, 64, 4, 2));
      refs.push_back(owners.back()->ref());
      owners.back()->send(refs.back(), std::array<std::uint8_t,1>{7});
      owners.back()->send(refs.back(), std::array<std::uint8_t,1>{99});
    }
    for (std::size_t i = 0; i < count; ++i) {
      workers.emplace_back([&, i] {
        try {
          owners[i]->dispatch_one(refs[i], [&](auto& ctx, auto message) {
            require(message.size() == 1 && message[0] == 7, "unexpected DATA");
            auto h = ctx.heap_alloc(8);
            ctx.heap_write(h, 0, std::array<std::uint8_t,1>{7});
            {
              std::unique_lock lock(mutex);
              ++entered;
              cv.notify_all();
              cv.wait(lock, [&]{ return release; });
            }
            throw std::runtime_error("expected simultaneous owner failure");
          });
        } catch (...) { errors[i] = std::current_exception(); }
      });
    }
    {
      std::unique_lock lock(mutex);
      require(cv.wait_for(lock, std::chrono::seconds(15),
                          [&]{ return entered == count; }),
              "not all physical turns entered");
    }
    for (std::size_t i = 0; i < count; ++i) {
      owners[i]->stop();
      require(owners[i]->queued() == 0, "STOP retained queued DATA");
      denied([&]{ owners[i]->restart(); }, "restart before physical exit");
      denied([&]{ owners[i]->send(refs[i], std::array<std::uint8_t,1>{1}); },
             "STOP allowed old DATA authority");
    }
    require(budget.reserved() == (count + 1) * credits,
            "STOP prematurely refunded a live physical turn");
    sibling.send(sibling_ref, std::array<std::uint8_t,1>{42});
    require(sibling.dispatch_one(sibling_ref, [](auto&, auto message) {
      require(message.size() == 1 && message[0] == 42, "sibling DATA corrupted");
    }), "sibling failed while peers were retiring");
    join();
    require(budget.reserved() == credits, "failed owners leaked credits");
    for (std::size_t i = 0; i < count; ++i) {
      require(errors[i] != nullptr, "worker did not report expected failure");
      try { std::rethrow_exception(errors[i]); }
      catch (const std::runtime_error& e) {
        require(std::string_view(e.what()) == "expected simultaneous owner failure",
                "unexpected worker failure");
      }
      require(owners[i]->stopped(), "failed owner still live");
      const auto next = owners[i]->restart();
      require(next.generation == refs[i].generation + 1, "generation mismatch");
      denied([&]{ owners[i]->send(refs[i], std::array<std::uint8_t,1>{1}); },
             "retired owner reference revived");
      owners[i]->send(next, std::array<std::uint8_t,1>{42});
      require(owners[i]->dispatch_one(next, [](auto& ctx, auto message) {
        auto h = ctx.heap_alloc(8);
        std::array<std::uint8_t,1> out{255};
        ctx.heap_read(h, 0, out);
        require(out[0] == 0 && message.size() == 1 && message[0] == 42,
                "replacement memory or DATA corrupted");
      }), "replacement failed");
      owners[i]->stop();
      require(budget.reserved() == credits, "replacement leaked credits");
    }
    sibling.stop();
    require(budget.reserved() == 0 &&
        ActorMemoryAggregateBudgetV1::process().reserved() == baseline,
        "aggregate reservation leak");
  } catch (...) {
    join();
    throw;
  }
}

static void cooperative_turn_cancellation() {
  const auto baseline=ActorMemoryAggregateBudgetV1::process().reserved();
  ActorMemoryAggregateBudgetV1 budget(640);
  ActorIncarnationOwnerV1 actor(9301,budget,256,64,4,2);
  ActorIncarnationOwnerV1 sibling(9302,budget,256,64,4,2);
  const auto ref=actor.ref(), peer=sibling.ref();
  std::optional<OwnerScopeSignalV1::Handle> stale;
  for(unsigned i=0;i<64;++i) {
    actor.send(ref,std::array<std::uint8_t,1>{17});
    require(actor.dispatch_one(ref,[&](auto& ctx,auto){
      if(stale) require(!stale->cancel(),"old turn signal cancelled successor");
      require(!ctx.is_cancelled(),"replacement turn initially cancelled");
      auto h=ctx.heap_alloc(8);
      ctx.heap_write(h,0,std::array<std::uint8_t,1>{17});
      auto e=ctx.begin_frames();
      auto frame=ctx.frame_push(e,8);
      ctx.frame_write(e,frame,0,std::array<std::uint8_t,1>{29});
      stale.emplace(ctx.cancellation_handle());
      std::atomic<unsigned> rejected{0};
      std::thread signal([&]{
        require(stale->cancel(),"first signal denied");
        require(!stale->cancel(),"duplicate signal accepted");
        try { std::array<std::uint8_t,1> out{};ctx.heap_read(h,0,out); }
        catch(const std::logic_error&) { ++rejected; }
      });
      signal.join();
      require(rejected==1 && ctx.is_cancelled(),"signal conferred carrier authority");
      denied([&]{(void)ctx.heap_alloc(1);},"cancelled allocation admitted");
      denied([&]{(void)ctx.begin_frames();},"cancelled frame root admitted");
      denied([&]{(void)ctx.frame_push(e,8);},"cancelled nested frame admitted");
      require(budget.reserved()==640,"cancel prematurely refunded native backing");
      std::array<std::uint8_t,1> out{};
      ctx.heap_read(h,0,out);require(out[0]==17,"existing heap changed");
      ctx.frame_read(e,frame,0,out);require(out[0]==29,"existing frame changed");
      ctx.frame_pop(e,frame);ctx.finish_frames(e);ctx.heap_drop(h);
    }),"cancelled turn did not finish cleanup");
    require(!actor.stopped() && !stale->cancel(),"turn cancellation stopped actor or remained live");
    sibling.send(peer,std::array<std::uint8_t,1>{43});
    require(sibling.dispatch_one(peer,[](auto& ctx,auto msg){
      require(msg[0]==43,"sibling DATA changed");
      auto h=ctx.heap_alloc(8);ctx.heap_drop(h);
    }),"sibling failed");
  }
  actor.stop();sibling.stop();
  require(budget.reserved()==0 && ActorMemoryAggregateBudgetV1::process().reserved()==baseline,
          "cancelled turn leaked credit");
  std::cout<<"FORGE_COOPERATIVE_TURN_CANCELLATION_PASS cycles=64\n";
}

static void explicit_lexical_child_cancellation() {
  ActorMemoryAggregateBudgetV1 budget(640);
  ActorIncarnationOwnerV1 parent(9401,budget,256,64,4,2);
  ActorIncarnationOwnerV1 child(9402,budget,256,64,4,2);
  const auto p=parent.ref(), c=child.ref();
  for(unsigned i=0;i<64;++i) {
    parent.send(p,std::array<std::uint8_t,1>{17});
    child.send(c,std::array<std::uint8_t,1>{29});
    child.send(c,std::array<std::uint8_t,1>{43});
    require(parent.dispatch_one(p,[&](auto& outer,auto){
      auto signal=outer.cancellation_handle();
      require(child.dispatch_one(c,[&](auto& inner,auto msg){
        require(msg[0]==29,"child DATA changed");
        auto h=inner.heap_alloc(8);
        inner.heap_write(h,0,std::array<std::uint8_t,1>{29});
        std::thread cancel([&]{require(signal.cancel(),"parent signal denied");});
        cancel.join();
        require(inner.is_cancelled(),"ancestor cancellation not inherited");
        denied([&]{(void)inner.heap_alloc(8);},"cancelled child admitted heap");
        denied([&]{(void)inner.begin_frames();},"cancelled child admitted frames");
        std::array<std::uint8_t,1> out{};
        inner.heap_read(h,0,out);require(out[0]==29,"existing child bytes changed");
        inner.heap_drop(h);
      },&outer),"child did not dispatch");
      denied([&]{child.dispatch_one(c,[](auto&,auto){},&outer);},
             "cancelled parent dispatched child");
      require(child.queued()==1,"denied child consumed DATA");
    }),"parent did not dispatch");
    require(child.dispatch_one(c,[](auto& inner,auto msg){
      require(!inner.is_cancelled() && msg[0]==43,"independent dispatch inherited old signal");
      auto h=inner.heap_alloc(8);inner.heap_drop(h);
    }),"independent dispatch denied");
  }
  parent.stop();child.stop();
  require(budget.reserved()==0,"nested cancellation leaked backing");
  std::cout<<"FORGE_LEXICAL_CANCELLATION_PASS cycles=64\n";
}
static void child_only_signal_race() {
  const auto baseline=ActorMemoryAggregateBudgetV1::process().reserved();
  ActorMemoryAggregateBudgetV1 budget(960);
  ActorIncarnationOwnerV1 parent(9501,budget,256,64,4,2);
  ActorIncarnationOwnerV1 child(9502,budget,256,64,4,2);
  ActorIncarnationOwnerV1 leaf(9503,budget,256,64,4,2);
  const auto p=parent.ref(), c=child.ref(), l=leaf.ref();
  for(unsigned i=0;i<64;++i){
    parent.send(p,std::array<std::uint8_t,1>{17});
    child.send(c,std::array<std::uint8_t,1>{29});
    child.send(c,std::array<std::uint8_t,1>{43});
    leaf.send(l,std::array<std::uint8_t,1>{31});
    require(parent.dispatch_one(p,[&](auto& outer,auto){
      std::optional<OwnerScopeSignalV1::Handle> stale;
      require(child.dispatch_one(c,[&](auto& inner,auto msg){
        require(msg[0]==29,"child DATA changed");
        stale.emplace(inner.cancellation_handle());
        require(leaf.dispatch_one(l,[&](auto& grand,auto leaf_msg){
          require(leaf_msg[0]==31,"leaf DATA changed");
          auto h=grand.heap_alloc(8);
          grand.heap_write(h,0,std::array<std::uint8_t,1>{31});
          std::atomic<unsigned> ready{0},winners{0};
          std::atomic<bool> go{false};
          std::array<std::jthread,4> threads;
          try {for(auto& t:threads)t=std::jthread([&]{++ready;while(!go.load())std::this_thread::yield();if(stale->cancel())++winners;});}
          catch(...){go.store(true);throw;}
          while(ready.load()!=4)std::this_thread::yield();
          go.store(true);
          for(auto& t:threads)t.join();
          require(winners==1 && inner.is_cancelled() && grand.is_cancelled() && !outer.is_cancelled(),"child cancellation race or isolation");
          denied([&]{(void)grand.heap_alloc(8);},"cancelled leaf admitted storage");
          std::array<std::uint8_t,1> out{};
          grand.heap_read(h,0,out);require(out[0]==31,"existing leaf bytes changed");
          grand.heap_drop(h);
        },&inner),"leaf dispatch denied");
        require(budget.reserved()==960,"cancel refunded live owner");
      },&outer),"child dispatch denied");
      require(!stale->cancel()&&!outer.is_cancelled(),"retired child signal affected parent");
      require(child.dispatch_one(c,[&](auto& sibling,auto msg){
        require(!sibling.is_cancelled() && msg[0]==43,"fresh sibling inherits old signal");
        auto h=sibling.heap_alloc(8);sibling.heap_drop(h);
      },&outer),"fresh sibling dispatch denied");
    }),"parent dispatch denied");
  }
  parent.stop();child.stop();leaf.stop();
  require(budget.reserved()==0 && ActorMemoryAggregateBudgetV1::process().reserved()==baseline,"child signal race leaked backing");
  std::cout<<"FORGE_CHILD_SIGNAL_RACE_PASS cycles=64 competing_signals=256\n";
}
int main() {
  child_only_signal_race();
  explicit_lexical_child_cancellation();
  cooperative_turn_cancellation();
  simultaneous_owner_failures();
  ActorMemoryAggregateBudgetV1 budget(1024);
  const auto initial = ActorMemoryAggregateBudgetV1::process().reserved();
  // Each actor reserves exactly 256 heap bytes + 64 frame bytes.
  ActorIncarnationOwnerV1 actorA(8401, budget, 256, 64, 4, 2);
  ActorIncarnationOwnerV1 actorB(8402, budget, 256, 64, 4, 2);
  const auto refA = actorA.ref();
  const auto refB = actorB.ref();
  require(budget.reserved() == 640 &&
          ActorMemoryAggregateBudgetV1::process().reserved() == initial + 640,
          "independent actor incarnation budgets were not reserved");

  std::optional<ActorMemoryHeapHandle> staleHeap;
  std::array<std::uint8_t,3> msgA{42, 8, 3};
  actorA.send(refA, msgA);
  msgA[0] = 1; // mailbox must own a deep copy
  require(actorA.queued() == 1, "one bounded actor message expected");
  require(actorA.dispatch_one(refA, [&](auto& ctx,
                                      std::span<const std::uint8_t> message) {
    require(message.size() == 3 && message[0] == 42,
            "mailbox message was not copied");
    auto h = ctx.heap_alloc(8);
    staleHeap = h;
    ctx.heap_write(h, 0, std::array<std::uint8_t,1>{42});
    auto e = ctx.begin_frames();
    auto frame = ctx.frame_push(e, 16);
    std::array<std::uint8_t,1> result{};
    ctx.heap_read(h, 0, result);
    require(result[0] == 42, "actor heap bytes missing");
    ctx.frame_write(e, frame, 0, result);
    ctx.frame_read(e, frame, 0, result);
    require(result[0] == 42, "actor frame bytes missing");

    // All actor memory operations require the original carrier and turn.
    std::atomic<int> rejected{0};
    std::thread outsider([&] {
      std::array<std::uint8_t,1> foreignResult{};
      // All three operations must authenticate the carrier before touching
      // private native state, including allocating fresh heap credits.
      try { ctx.heap_read(h, 0, foreignResult); }
      catch (const std::logic_error&) { ++rejected; }
      try { (void)ctx.heap_alloc(1); }
      catch (const std::logic_error&) { ++rejected; }
      try { ctx.frame_read(e, frame, 0, foreignResult); }
      catch (const std::logic_error&) { ++rejected; }
    });
    outsider.join();
    require(rejected == 3,
            "foreign carrier used heap read/allocation or guest frame access");
    ctx.frame_read(e, frame, 0, result);
    require(result[0] == 42,
            "rejected off-carrier operations corrupted the valid actor frame");

    // Nested dispatch may not reenter an actor on the same carrier.
    denied([&] { actorA.dispatch_one(refA,
          [](auto&, auto) {}); }, "reentrant actor dispatch was admitted");
    ctx.frame_pop(e, frame);
    ctx.finish_frames(e);
  }), "actor A's message was not dispatched");
  require(actorA.queued() == 0 && !actorA.stopped(),
          "healthy message dispatch did not complete");

  actorB.send(refB, std::array<std::uint8_t,1>{9});
  require(actorB.dispatch_one(refB, [&](auto& ctx, auto) {
    auto e = ctx.begin_frames();
    auto frame = ctx.frame_push(e, 8);
    ctx.frame_write(e, frame, 0, std::array<std::uint8_t,1>{42});
    std::array<std::uint8_t,1> answer{};
    ctx.frame_read(e, frame, 0, answer);
    require(answer[0] == 42, "sibling actor frame corrupted");
    ctx.frame_pop(e, frame);
    ctx.finish_frames(e);
  }), "actor B's message not processed");

  // STOP races an actively executing handler. Mailbox authority is revoked
  // immediately, but native buffers must remain reserved until the carrier
  // leaves the physical turn. No UAF, no early quota refund.
  std::atomic<bool> entered{false}, release{false}, stoppedAccess{false};
  std::exception_ptr workerError;
  actorA.send(refA, std::array<std::uint8_t,1>{1});
  std::thread worker([&] {
    try {
      actorA.dispatch_one(refA, [&](auto& ctx, auto) {
        auto h = ctx.heap_alloc(8);
        entered.store(true, std::memory_order_release);
        while (!release.load(std::memory_order_acquire))
          std::this_thread::yield();
        try { std::array<std::uint8_t,1> out{};
              ctx.heap_read(h, 0, out); }
        catch (const std::logic_error&) {
          stoppedAccess.store(true, std::memory_order_release);
        }
      });
    } catch (...) { workerError = std::current_exception(); }
  });
  const auto admissionDeadline = std::chrono::steady_clock::now() +
                                 std::chrono::seconds(5);
  while (!entered.load(std::memory_order_acquire) &&
         std::chrono::steady_clock::now() < admissionDeadline)
    std::this_thread::yield();
  if (!entered.load(std::memory_order_acquire)) {
    release.store(true, std::memory_order_release);
    worker.join();
    if (workerError) std::rethrow_exception(workerError);
    throw std::runtime_error("actor worker failed to enter dispatch turn");
  }
  actorA.stop();
  require(actorA.stopped() && budget.reserved() == 640,
          "STOP reclaimed native actor heap during active turn");
  denied([&] { actorA.send(refA, std::array<std::uint8_t,1>{2}); },
         "STOP allowed stale message admission");
  denied([&] { actorA.restart(); },
         "supervisor restarted before carrier quiescence");
  release.store(true, std::memory_order_release);
  worker.join();
  if (workerError) std::rethrow_exception(workerError);
  require(stoppedAccess.load(std::memory_order_acquire) &&
          budget.reserved() == 320,
          "STOP failed to revoke access and defer reclamation until unwind");

  // Supervisor restart creates a new generation and zeroed native memory.
  const auto refA2 = actorA.restart();
  require(refA2.generation == refA.generation + 1 &&
          budget.reserved() == 640, "restart did not reissue actor memory");
  denied([&] { actorA.send(refA, std::array<std::uint8_t,1>{1}); },
         "old generation continued to send after restart");
  denied([&] { actorA.dispatch_one(refA, [](auto&, auto) {}); },
         "old generation started a post-restart actor turn");
  actorA.send(refA2, std::array<std::uint8_t,1>{3});
  require(actorA.dispatch_one(refA2, [&](auto& ctx, auto) {
    std::array<std::uint8_t,1> result{};
    denied([&] { ctx.heap_read(*staleHeap, 0, result); },
           "restarted actor inherited old-generation allocation handle");
    auto h = ctx.heap_alloc(8);
    ctx.heap_read(h, 0, result);
    require(result[0] == 0, "new incarnation heap was not zero-initialized");
  }), "restarted actor did not admit a valid new message");

  // A caught terminal frame fault still stops actor A at the dispatch
  // boundary; B must continue executing independently on the same host.
  actorA.send(refA2, std::array<std::uint8_t,1>{4});
  denied([&] {
    actorA.dispatch_one(refA2, [&](auto& ctx, auto) {
      auto e = ctx.begin_frames();
      (void)ctx.frame_push(e, 48);
      denied([&] { (void)ctx.frame_push(e, 24); },
             "actor frame quota failed to reject overflow");
      // Swallow the quota exception; post-handler validation must still
      // treat this actor as failed and quarantine its memory.
    });
  }, "swallowed actor quota exception escaped handler validation");
  require(actorA.stopped() && budget.reserved() == 320,
          "terminal stack failure did not reclaim only failed actor");

  actorB.send(refB, std::array<std::uint8_t,1>{5});
  require(actorB.dispatch_one(refB, [&](auto& ctx, auto) {
    auto e = ctx.begin_frames();
    auto frame = ctx.frame_push(e, 8);
    ctx.frame_write(e, frame, 0, std::array<std::uint8_t,1>{42});
    std::array<std::uint8_t,1> out{};
    ctx.frame_read(e, frame, 0, out);
    require(out[0] == 42, "actor B failed after actor A stack exhaustion");
    ctx.frame_pop(e, frame);
    ctx.finish_frames(e);
  }), "healthy sibling stopped after failing actor");
  actorB.stop();
  actorA.stop();
  require(budget.reserved() == 0 &&
          ActorMemoryAggregateBudgetV1::process().reserved() == initial,
          "STOP and restart leaked native reservations");

  // A failed successor allocation cannot leave a half-admitted
  // incarnation, steal another actor's quota, or revive prior references.
  ActorMemoryAggregateBudgetV1 restartBudget(320);
  ActorIncarnationOwnerV1 restarting(8403, restartBudget, 256, 64, 4, 2);
  const auto beforeRestart = restarting.ref();
  restarting.stop();
  require(restartBudget.reserved() == 0,
          "stopped actor did not release its native reservation");
  ActorIncarnationOwnerV1 budgetHolder(8404, restartBudget, 256, 64, 4, 2);
  denied([&] { restarting.restart(); },
         "restart succeeded despite aggregate native-memory exhaustion");
  require(restarting.stopped() && restartBudget.reserved() == 320,
          "failed successor allocation left a partially active actor or leaked credit");
  denied([&] { (void)restarting.ref(); },
         "failed restart exposed a live actor reference");
  budgetHolder.stop();
  const auto recovered = restarting.restart();
  require(recovered.generation >= beforeRestart.generation + 2 &&
          restartBudget.reserved() == 320,
          "successor recovery reused denied generation or lost native budget");
  denied([&] { restarting.send(beforeRestart,
                            std::array<std::uint8_t,1>{9}); },
         "old actor reference was revived after quota-denied restart");

  // A thrown native host handler must scrub its message, stop only its
  // incarnation and refund its bytes, even without a frame protocol fault.
  restarting.send(recovered, std::array<std::uint8_t,1>{7});
  denied([&] {
    restarting.dispatch_one(recovered, [](auto&, auto) {
      throw std::runtime_error("synthetic trusted handler exception");
    });
  }, "trusted handler error escaped without actor-local containment");
  require(restarting.stopped() && restartBudget.reserved() == 0 &&
          ActorMemoryAggregateBudgetV1::process().reserved() == initial,
          "handler failure leaked native credits or corrupted process reservation");

  std::cout << "FORGE_ACTOR_OWNER_HOST_PASS"
            << "|turn=1|stop_restart=1|sibling=42|guest_atto=0|physical_stack=0\n";
}
