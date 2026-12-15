#include "runtime/ActorCooperativeScheduler.hpp"
#include <array>
#include <iostream>
#include <stdexcept>
using namespace oresforge::runtime;
static void check(bool x) { if(!x) throw std::runtime_error("scheduler receipt invariant"); }
template<class F> static void full(F f) {
  bool denied=false; try { f(); } catch(const std::length_error&) { denied=true; }
  check(denied);
}
int main() {
  const std::array<std::uint8_t,2> one{1,2}, two{3,4};
  auto& budget=ActorMemoryAggregateBudgetV1::process();
  const auto baseline=budget.reserved();
  for(unsigned mode=0;mode<4;++mode) for(unsigned i=0;i<32;++i) {
    ActorCooperativeScheduler scheduler(2);
    unsigned entered=0,returned=0,cleanup=0,sibling=0;
    auto actor=scheduler.spawn(1,128*1024,2048,[&](auto& d,auto msg,auto& processed) {
      check(msg.size()==2);
      check(msg[0]==1 && msg[1]==2);
      check(processed==0);
      ++entered;
      struct Guard { unsigned& cleanup; ~Guard(){++cleanup;} } guard{cleanup};
      d.yield();
      check(msg[0]==1 && msg[1]==2);
      if(mode==2) throw std::runtime_error("expected handler fault");
      ++returned;
    },1,2);
    auto peer=scheduler.spawn(2,128*1024,2048,[&](auto&,auto,auto&){++sibling;});
    scheduler.send(actor,one);
    check(scheduler.run_one() && entered==1 && returned==0 && cleanup==0);
    full([&]{scheduler.send(actor,two);});
    full([&]{scheduler.send(actor,{});});
    scheduler.send(peer,two);
    if(mode==1) scheduler.stop_actor(1);
    if(mode==3) scheduler.close_actor(1);
    check(scheduler.live_actors()==2 && cleanup==0 && budget.reserved()>baseline);
    bool fault=false;
    try {check(scheduler.run_one());}
    catch(const std::runtime_error& e) {
      if(std::string(e.what())!="expected handler fault") throw;
      fault=true;
    }
    check(fault==(mode==2));
    check(cleanup==1 && entered==1 && returned==(mode==0||mode==3?1u:0u));
    if(mode==0) {
      check(scheduler.live_actors()==2);
      scheduler.send(actor,two);
      scheduler.stop_actor(1);
    } else check(scheduler.live_actors()==1);
    scheduler.stop_all();
    check(scheduler.live_actors()==0 && scheduler.queued_turns()==0);
    check(cleanup==1 && budget.reserved()==baseline && sibling==0);
  }
  // Byte and slot credit are independent while an empty DATA is suspended.
  {
    ActorCooperativeScheduler s(1);
    unsigned seen=0;
    auto h=s.spawn(1,128*1024,2048,[&](auto& d,auto msg,auto&){
      check(msg.empty());++seen;d.yield();
    },1,2);
    s.send(h,{});check(s.run_one() && seen==1);
    full([&]{s.send(h,{});});
    check(s.run_one());
    s.send(h,{});s.stop_all();check(s.live_actors()==0 && seen==1);
  }
  check(budget.reserved()==baseline);
  std::cout<<"PASS Forge scheduler receipt cases=129 HOST_ONLY\n";
}
