#include "runtime/ActorAdtMailboxV1.hpp"
#include <atomic>
#include <iostream>
#include <thread>
using namespace oresforge::runtime;
using Box=ActorAdtMailboxV1;
using Wire=Box::Wire;
using Status=Box::PollStatus;
void check(bool v){if(!v)throw std::logic_error("generation conservation");}
int main(){
 for(unsigned i=0;i<512;++i){
  Box m(1,2,22);auto old=m.ref();
  check(m.try_send(old,Wire::None{}));check(m.try_send(old,Wire::SomeOk{9}));
  m.close_graceful();bool rejected=false;
  try{(void)m.restart_drained();}catch(const std::logic_error&){rejected=true;}
  check(rejected&&m.queued()==2);
  check(std::get<Box::Value>(m.poll(old))==Box::Value{Wire::None{}});
  check(std::get<Box::Value>(m.poll(old))==Box::Value{Wire::SomeOk{9}});
  std::atomic<bool> go{false};std::atomic<unsigned> wins{0},denials{0};
  auto restart=[&]{while(!go.load())std::this_thread::yield();try{auto next=m.restart_drained();check(next.generation==old.generation+1);++wins;}catch(const std::logic_error& e){if(std::string(e.what())!="restart requires closed and drained mailbox")throw;++denials;}};
  std::thread a(restart),b(restart);go=true;a.join();b.join();
  check(wins==1&&denials==1);
  auto next=m.ref();check(next.generation==old.generation+1);
  check(m.try_send(next,Wire::SomeOk{17}));check(m.try_send(next,Wire::None{}));
  check(!m.try_send(next,Wire::None{}));
  check(std::get<Status>(m.poll(old))==Status::Stale&&m.queued()==2);
  check(std::get<Box::Value>(m.poll(next))==Box::Value{Wire::SomeOk{17}});
  check(std::get<Box::Value>(m.poll(next))==Box::Value{Wire::None{}});
  m.close_graceful();
  // An old-generation poll racing a drained restart may observe Closed or Stale,
  // but it must never consume a message from the new generation.
  go=false;Status observed=Status::OpenEmpty;
  std::thread c([&]{while(!go.load())std::this_thread::yield();observed=std::get<Status>(m.poll(next));});
  std::thread d([&]{while(!go.load())std::this_thread::yield();auto fresh=m.restart_drained();check(m.try_send(fresh,Wire::SomeOk{33}));});
  go=true;c.join();d.join();
  check(observed==Status::Closed||observed==Status::Stale);
  auto fresh=m.ref();check(fresh.generation==next.generation+1);
  check(std::get<Box::Value>(m.poll(fresh))==Box::Value{Wire::SomeOk{33}});
  check(std::get<Status>(m.poll(fresh))==Status::OpenEmpty);
 }
 std::cout<<"FORGE_GENERATION_CONSERVATION_PASS|competing_restarts=512|poll_restart_races=512|guest=no\n";
}
