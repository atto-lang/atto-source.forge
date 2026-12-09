// Native stage-0 compiler output, not a mock callback or general actor proof.
#include "runtime/scalar_actor.hpp"
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string_view>
using Frames=oresforge::runtime::ActorFrameStack;
using Actor=oresforge::runtime::ScalarActor;
extern "C" void oresforge_actor_init(OresActorI64Heap*,std::uint64_t,std::uint64_t,Frames&);
extern "C" std::int64_t oresforge_actor_handle(OresActorI64Heap*,std::uint64_t,std::uint64_t,std::int64_t,Frames&);
static void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
template<class F> static void exhausted(F f){
  bool denied=false;
  try{f();}catch(const std::runtime_error& e){check(std::string_view(e.what())=="logical guest fuel exhausted","wrong exhaustion diagnostic");denied=true;}
  check(denied,"missing exhaustion");
}
static std::int64_t read(OresActorI64Heap* h,OresActorTurn t){
  if constexpr(PROTECTED){
    auto loan=ores_actor_i64_heap_field_borrow(h,t,0);
    auto value=ores_actor_i64_heap_loan_read(h,t,loan);
    ores_actor_i64_heap_release(h,loan);
    return value;
  }else return ores_actor_i64_heap_field_read(h,t.domain,t.epoch,0);
}
static void finish(OresActorI64Heap* h,OresActorTurn t){
  ores_actor_i64_heap_leave(h,t);ores_actor_i64_heap_retire(h);
  check(ores_actor_i64_heap_try_destroy(h)==1,"heap or loan leaked");
}
int main(){
 try{
  // Initialization consumes exactly one unit even with no mailbox message.
  {
    Actor a(1,1,2,oresforge_actor_init,oresforge_actor_handle,1);
    auto ref=a.ref();
    check(a.run_one().status==Actor::Turn::Initialized,"init-only status");
    check(a.run_one().status==Actor::Turn::Empty,"empty turn");
    check(a.try_send(ref,2)==Actor::Send::Accepted,"send");
    exhausted([&]{(void)a.run_one();});
    check(a.done()&&a.queued()==0&&a.frame_stack().retired(),"exhaustion lifecycle");
  }
  // Inspect the real heap after denial, independent of callback return value.
  {
    auto* h=ores_actor_i64_heap_open(2,1,1);
    auto t=ores_actor_i64_heap_enter(h,2,1);
    Frames frames(2,1,2,16,1);
    {
      Frames::Turn turn(frames);auto token=frames.current_turn();
      oresforge_actor_init(h,t.domain,t.epoch,frames);
      check(frames.remaining_fuel(token)==0,"initializer did not charge exactly once");
      check(read(h,t)==INITIAL,"wrong initial field");
      exhausted([&]{(void)oresforge_actor_handle(h,t.domain,t.epoch,2,frames);});
      check(frames.poisoned(),"denial did not poison frame authority");
      check(read(h,t)==INITIAL,"denied handler changed heap");
    }
    finish(h,t);
  }
  // Denial before initializer effects: host initialization must still succeed.
  {
    auto* h=ores_actor_i64_heap_open(3,1,1);
    auto t=ores_actor_i64_heap_enter(h,3,1);
    Frames frames(3,1,2,16,1);
    {
      Frames::Turn turn(frames);auto token=frames.current_turn();
      frames.admit_bounded_callback(token);
      exhausted([&]{oresforge_actor_init(h,t.domain,t.epoch,frames);});
      check(frames.poisoned(),"initializer denial did not poison");
      if constexpr(PROTECTED) ores_actor_i64_heap_field_init_protected(h,t.domain,t.epoch,0,91);
      else ores_actor_i64_heap_field_init_mutable(h,t.domain,t.epoch,0,91);
      check(read(h,t)==91,"denied initializer published field");
    }
    finish(h,t);
  }
  // A committed charge is not refunded on arithmetic failure. The frame
  // and protected loan must be settled before another host access.
  {
    auto* h=ores_actor_i64_heap_open(4,1,1);
    auto t=ores_actor_i64_heap_enter(h,4,1);
    Frames frames(4,1,2,16,3);
    {
      Frames::Turn turn(frames);auto token=frames.current_turn();
      oresforge_actor_init(h,t.domain,t.epoch,frames);
      check(frames.remaining_fuel(token)==2,"init debit");
      if constexpr(READ_ONLY){
        check(oresforge_actor_handle(h,t.domain,t.epoch,2,frames)==INITIAL,"read result");
      }else{
        bool failed=false;try{(void)oresforge_actor_handle(h,t.domain,t.epoch,OVERFLOW_INPUT,frames);}
        catch(const std::overflow_error&){failed=true;}
        check(failed,"arithmetic fault missing");
      }
      check(frames.remaining_fuel(token)==1,"handler charge lost or duplicated");
      check(frames.depth(token)==0,"frame not settled");
      check(read(h,t)==INITIAL,"fault/read changed state");
      check(oresforge_actor_handle(h,t.domain,t.epoch,2,frames)==EXPECTED,"post-fault/read result");
      check(frames.remaining_fuel(token)==0&&frames.depth(token)==0,"final debit/frame");
      check(read(h,t)==EXPECTED,"post-handler field");
    }
    finish(h,t);
  }
  std::cout<<"EMITTED_FUEL_BOUNDARY_PASS init=3 handler=3 heap_checks=1\n";
 }catch(const std::exception& e){std::cerr<<"EMITTED_FUEL_BOUNDARY_FAIL "<<e.what()<<"\n";return 1;}
}
