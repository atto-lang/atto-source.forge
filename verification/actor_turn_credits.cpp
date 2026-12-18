#include "runtime/actor_turn_credits.hpp"
#include <atomic>
#include <cstdlib>
#include <iostream>
#include <new>
#include <thread>
#include <type_traits>
#include <vector>
using oresforge::runtime::ActorPhysicalTurnCredits;
using Gate = ActorPhysicalTurnCredits;
static_assert(!std::is_aggregate_v<Gate::Claim>);
static_assert(!std::is_default_constructible_v<Gate::Claim>);
static_assert(!std::is_constructible_v<Gate::Claim,std::uint64_t,std::uint64_t,std::uint8_t>);
static void require(bool ok) { if (!ok) std::abort(); }
int main() {
  Gate a, b;
  auto x=a.try_acquire(), y=b.try_acquire();
  require(x && y && !a.try_acquire());
  require(!a.release(*y) && !b.release(*x));
  require(a.release(*x) && !a.release(*x));
  auto z=a.try_acquire(); require(z && !a.release(*x));
  a.retire(); require(!a.try_acquire() && !a.quiescent());
  require(a.release(*z) && a.quiescent());
  require(b.release(*y));
  alignas(Gate) unsigned char storage[sizeof(Gate)];
  auto* old=new(storage) Gate;
  auto stale=old->try_acquire(); require(stale && old->release(*stale));
  old->retire(); require(old->quiescent()); old->~Gate();
  auto* fresh=new(storage) Gate;
  auto live=fresh->try_acquire(); require(live && !fresh->release(*stale));
  require(fresh->release(*live)); fresh->retire(); fresh->~Gate();
  for (auto invalid : {std::size_t{0},std::size_t{4}}) {
    bool denied=false;
    try { Gate bad(invalid); } catch (const std::invalid_argument&) { denied=true; }
    require(denied);
  }
  for (int round=0;round<100;++round) {
    Gate gate(3);
    std::atomic<int> ready{0}, attempted{0}, admitted{0};
    std::atomic<bool> launch{false}, release{false};
    std::vector<std::thread> workers;
    for(int i=0;i<12;++i) workers.emplace_back([&]{
      ready.fetch_add(1,std::memory_order_release);
      while(!launch.load(std::memory_order_acquire)) std::this_thread::yield();
      auto claim=gate.try_acquire();
      if(claim) admitted.fetch_add(1,std::memory_order_relaxed);
      attempted.fetch_add(1,std::memory_order_release);
      if(!claim) return;
      while(!release.load(std::memory_order_acquire)) std::this_thread::yield();
      require(gate.release(*claim));
    });
    while(ready.load(std::memory_order_acquire)!=12) std::this_thread::yield();
    launch.store(true,std::memory_order_release);
    if(round%2==0) gate.retire(); // race admission against closure
    while(attempted.load(std::memory_order_acquire)!=12) std::this_thread::yield();
    gate.retire(); require(!gate.try_acquire());
    const auto count=admitted.load(std::memory_order_relaxed);
    require(count>=0 && count<=3);
    require(gate.active()==static_cast<std::size_t>(count));
    require(gate.quiescent()==(count==0));
    release.store(true,std::memory_order_release);
    for(auto& worker:workers) worker.join();
    require(gate.active()==0 && gate.quiescent());
  }
  std::cout << "PASS actor turn credits: foreign/stale denial, 100 contention/retirement rounds\n";
}
