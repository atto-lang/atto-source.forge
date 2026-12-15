// Actual host ActorFrameStack API witness; not native machine-stack certification.
#include "runtime/actor_frames.hpp"
#include <array>
#include <barrier>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <thread>
using oresforge::runtime::ActorFrameStack;
static unsigned checks=0;
static void need(bool ok){if(!ok)throw std::runtime_error("frame retirement mismatch");++checks;}
template<class E,class F>static void deny(F f){bool rejected=false;try{f();}catch(const E&){rejected=true;}need(rejected);}
int main(){
  unsigned histories=0;
  for(unsigned round=0;round<128;++round){
    ActorFrameStack actor(1,1,4,32,64),peer(1,1,4,32,64);
    ActorFrameStack::Token old;
    ActorFrameStack::Frame outer,stale,live;
    const std::array<std::uint8_t,4> data{42,9,8,7},zero{};
    std::array<std::uint8_t,4> out{};
    {
      ActorFrameStack::Turn turn(actor),other(peer);
      auto t=actor.current_turn(),p=peer.current_turn();
      old=t;outer=actor.push(t,8);stale=actor.push(t,8);
      actor.write(t,stale,0,data);actor.pop(t,stale);
      live=actor.push(t,8);
      actor.read(t,live,0,out);need(out==zero);
      deny<std::logic_error>([&]{actor.read(t,stale,0,out);});
      deny<std::logic_error>([&]{actor.read(p,live,0,out);});
      auto sibling=peer.push(p,8);peer.write(p,sibling,0,data);
      actor.write(t,outer,0,data);actor.write(t,live,0,data);
      // Preserve live frames across normal turn exit, then change carrier.
      need(actor.depth(t)==2);
      peer.pop(p,sibling);
    }
    std::barrier ready(2),retired(2);
    std::exception_ptr error;
    std::thread carrier([&]{
      // Always rendezvous even if an assertion fails, avoiding a hung test.
      try{
        ActorFrameStack::Turn turn(actor);
        auto t=actor.current_turn();
        try{
          deny<std::logic_error>([&]{actor.read(old,outer,0,out);});
          actor.read(t,outer,0,out);need(out==data);
          actor.read(t,live,0,out);need(out==data);
          need(actor.depth(t)==2);
        }catch(...){error=std::current_exception();}
        ready.arrive_and_wait();retired.arrive_and_wait();
        if(!error)try{
          deny<std::logic_error>([&]{(void)actor.current_turn();});
          out.fill(255);
          deny<std::logic_error>([&]{actor.read(t,live,0,out);});
          need((out==std::array<std::uint8_t,4>{255,255,255,255}));
          deny<std::logic_error>([&]{actor.write(t,live,0,data);});
          deny<std::logic_error>([&]{actor.pop(t,live);});
          deny<std::logic_error>([&]{(void)actor.push(t,1);});
          deny<std::logic_error>([&]{actor.admit_bounded_callback(t);});
        }catch(...){error=std::current_exception();}
      }catch(...){error=std::current_exception();ready.arrive_and_wait();retired.arrive_and_wait();}
    });
    ready.arrive_and_wait();
    actor.retire();actor.retire();
    retired.arrive_and_wait();carrier.join();
    if(error)std::rethrow_exception(error);
    need(actor.retired()&&!actor.poisoned());
    deny<std::logic_error>([&]{ActorFrameStack::Turn turn(actor);});
    {ActorFrameStack::Turn turn(peer);auto p=peer.current_turn();
     auto f=peer.push(p,8);peer.read(p,f,0,out);need(out==zero);
     deny<std::logic_error>([&]{peer.read(p,outer,0,out);});
     peer.write(p,f,0,data);peer.read(p,f,0,out);need(out==data);
     peer.pop(p,f);}
    ++histories;
  }
  // Separate terminal poison and idle retirement paths.
  {ActorFrameStack a(1,1,1,4);{ActorFrameStack::Turn turn(a);auto t=a.current_turn();
   (void)a.push(t,4);deny<std::length_error>([&]{(void)a.push(t,1);});need(a.poisoned());}
   deny<std::logic_error>([&]{ActorFrameStack::Turn turn(a);});a.retire();need(a.retired());}
  {ActorFrameStack a(1,1,1,4);a.retire();a.retire();need(a.retired());
   deny<std::logic_error>([&]{ActorFrameStack::Turn turn(a);});}
  need(histories==128);
  std::cout<<"FORGE_FRAME_RETIREMENT_PASS histories="<<histories<<" checks="<<checks<<" terminal_controls=2\n";
}
