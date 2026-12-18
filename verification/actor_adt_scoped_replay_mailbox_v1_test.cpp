#include "runtime/ActorAdtScopedReplayMailboxV1.hpp"
#include <atomic>
#include <iostream>
#include <thread>
using B=oresforge::runtime::ActorAdtScopedReplayMailboxV1;
static void check(bool b){if(!b)throw std::runtime_error("scoped invariant");}
template<class F>static void deny(F f){try{f();}catch(const std::logic_error&){return;}throw std::runtime_error("expected denial");}
int main(){
  B b(2,2,14,3);
  const B::Value v=B::Box::Wire::None{};
  const B::Id a{1,1,1,2,1},c{1,1,2,2,1},d{1,1,3,2,1};
  check(b.try_send(c,v)&&b.try_send(a,v));check(!b.try_send(d,v));
  auto head=b.replay_head();
  for(auto wrong:{a,B::Id{9,1,2,2,1},B::Id{1,9,2,2,1},B::Id{1,1,2,9,1},B::Id{1,1,2,2,9}}){
    check(!b.replay_poll(B::Message{wrong,v}));check(b.replay_head()==head&&b.queued()==2);
  }
  check(!b.replay_poll(B::Message{c,B::Box::Wire::SomeOk{1}}));
  check(b.replay_poll(head).has_value());deny([&]{(void)b.try_send(c,v);});
  check(b.try_send(d,v));check(b.replay_poll(B::Message{a,v}).has_value());
  b.close_graceful();deny([&]{b.restart_drained();});check(b.replay_poll(B::Message{d,v}).has_value());
  check(b.replay_head()==B::Head{B::Status::Closed});
  b.restart_drained();deny([&]{(void)b.try_send(a,v);});
  const B::Id fresh{1,1,1,2,2};
  check(b.try_send(fresh,v));check(b.abort()==1&&!b.replay_poll(B::Message{fresh,v}));
  for(int i=0;i<128;++i){
    B race(2,1,7,1);check(race.try_send(a,v));auto expected=race.replay_head();
    std::atomic<int> count=0;auto consume=[&]{if(race.replay_poll(expected))++count;};
    std::thread x(consume),y(consume);x.join();y.join();
    check(count==1&&race.queued()==0);deny([&]{(void)race.try_send(c,v);});
  }
  std::cout<<"FORGE_SCOPED_REPLAY_PASS races=128\n";
}
