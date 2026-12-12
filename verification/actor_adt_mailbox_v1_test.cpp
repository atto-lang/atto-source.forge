#include "runtime/ActorAdtMailboxV1.hpp"
#include "actor_mailbox_concurrent_history_v1.hpp"
#include <iostream>
#include <thread>
#include <atomic>
#include <string>
using oresforge::runtime::ActorAdtMailboxV1;
using Wire=ActorAdtMailboxV1::Wire;
using Value=Wire::Value;
void check(bool ok,const char* why){if(!ok)throw std::logic_error(why);}
template<class E,class F>void deny(F f){try{f();}catch(const E&){return;}throw std::logic_error("expected rejection");}
namespace history = atto_mailbox_history_v1;
struct NativeHistoryAdapter {
  ActorAdtMailboxV1 box{1,2,30};
  oresforge::runtime::ActorRef expected=box.ref();
  history::Outcome execute(history::Input in){
    using history::Kind;using history::Op;
    switch(in.op){
    case Op::Send:
      try{return {box.try_send(expected,Wire::SomeOk{in.value})?Kind::Ok:Kind::Full};}
      catch(const std::runtime_error& e){if(std::string(e.what())=="closed or stale actor")return {Kind::Closed};throw;}
    case Op::Poll:{
      const auto out=box.poll(expected);
      if(const auto* v=std::get_if<Value>(&out))return {Kind::Message,static_cast<int>(std::get<Wire::SomeOk>(*v).value)};
      const auto status=std::get<ActorAdtMailboxV1::PollStatus>(out);
      history::require(status!=ActorAdtMailboxV1::PollStatus::Stale,"unexpected stale reference");
      return {status==ActorAdtMailboxV1::PollStatus::Closed?Kind::Closed:Kind::Empty};
    }
    case Op::Close:box.close_graceful();return {Kind::Ok};
    case Op::Abort:return {Kind::Discarded,static_cast<int>(box.abort())};
    }
    throw std::logic_error("unknown history operation");
  }
  history::State drain_state(){
    history::State s;
    for(unsigned i=0;i<3;++i){
      const auto out=execute({history::Op::Poll});
      if(out.kind==history::Kind::Message){s.queue.push_back(out.value);continue;}
      history::require(out.kind==history::Kind::Closed||out.kind==history::Kind::Empty,"invalid terminal observation");
      s.closed=out.kind==history::Kind::Closed;
      history::require(box.queued()==0,"native residual queue");
      return s;
    }
    throw std::logic_error("native residual queue exceeded capacity");
  }
};
int main(){
  ActorAdtMailboxV1 a(1,2,30),b(1,2,30);
  auto ref=a.ref();
  Value x=Wire::SomeOk{42},y=Wire::SomeOk{-1};
  check(a.try_send(ref,x),"initial send");x=Wire::None{};
  check(a.try_send(ref,y),"second send");
  check(!a.try_send(ref,x),"slot full");
  deny<std::runtime_error>([&]{(void)a.try_send(b.ref(),x);});
  check(a.queued()==2,"rejected send altered queue");
  check(a.receive()==Value{Wire::SomeOk{42}},"owned value");
  check(a.receive()==y,"FIFO");
  check(!a.receive(),"empty");
  Value bad=Wire::SomeErr{std::string(257,'x')};
  deny<std::invalid_argument>([&]{(void)a.try_send(ref,bad);});
  check(a.queued()==0,"invalid encoded value published");
  check(a.try_send(ref,Wire::SomeErr{"é"}),"valid error");
  a.close();check(a.queued()==0&&!a.receive(),"close discard");
  deny<std::runtime_error>([&]{(void)a.try_send(ref,x);});
  auto fresh=a.restart();deny<std::runtime_error>([&]{(void)a.try_send(ref,x);});
  check(a.try_send(fresh,x),"restart admission");check(a.receive()==x,"new incarnation delivery");
  {
    using Status=ActorAdtMailboxV1::PollStatus;
    ActorAdtMailboxV1 typed(7,2,30), foreign(7,2,30);
    auto old=typed.ref();
    check(std::get<Status>(typed.poll(old))==Status::OpenEmpty,"open empty");
    check(typed.try_send(old,Wire::None{}),"typed send");
    check(std::get<Status>(typed.poll(foreign.ref()))==Status::Stale,"foreign poll");
    check(typed.queued()==1,"foreign poll changed queue");
    check(std::get<Value>(typed.poll(old))==Value{Wire::None{}},"typed None");
    check(typed.try_send(old,Wire::SomeOk{42}),"queued for discard");
    typed.close();
    check(std::get<Status>(typed.poll(old))==Status::Closed,"closed");
    auto next=typed.restart();
    check(typed.try_send(next,Wire::SomeOk{43}),"new send");
    check(std::get<Status>(typed.poll(old))==Status::Stale,"stale poll");
    check(std::get<Value>(typed.poll(next))==Value{Wire::SomeOk{43}},"replacement delivery");
    check(std::get<Status>(typed.poll(next))==Status::OpenEmpty,"replacement empty");
  }
  // Graceful closure must preserve the FIFO, reject admission, and fence restart.
  {
    using Status=ActorAdtMailboxV1::PollStatus;
    ActorAdtMailboxV1 graceful(8,3,33);
    auto old=graceful.ref();
    deny<std::logic_error>([&]{(void)graceful.restart_drained();});
    check(graceful.try_send(old,Wire::SomeOk{17}),"graceful send");
    check(graceful.try_send(old,Wire::None{}),"graceful None");
    check(graceful.try_send(old,Wire::SomeErr{"é"}),"graceful error");
    graceful.close_graceful();graceful.close_graceful();
    deny<std::runtime_error>([&]{(void)graceful.try_send(old,Wire::None{});});
    deny<std::logic_error>([&]{(void)graceful.restart_drained();});
    check(graceful.queued()==3,"close or rejected restart lost DATA");
    check(std::get<Value>(graceful.poll(old))==Value{Wire::SomeOk{17}},"graceful FIFO");
    check(std::get<Value>(graceful.poll(old))==Value{Wire::None{}},"graceful None");
    check(std::get<Value>(graceful.poll(old))==Value{Wire::SomeErr{"é"}},"graceful error");
    check(std::get<Status>(graceful.poll(old))==Status::Closed,"closed drained");
    check(graceful.abort()==0,"empty abort");
    auto next=graceful.restart_drained();
    check(std::get<Status>(graceful.poll(old))==Status::Stale,"retired generation");
    check(graceful.try_send(next,Wire::SomeOk{9}),"replacement admission");
    check(std::get<Value>(graceful.poll(next))==Value{Wire::SomeOk{9}},"replacement DATA");
  }
  // Competing aborts must account for each discarded record exactly once.
  for(int i=0;i<64;++i){
    ActorAdtMailboxV1 forced(9,2,22);auto old=forced.ref();
    check(forced.try_send(old,Wire::None{}),"abort None");
    check(forced.try_send(old,Wire::SomeOk{7}),"abort Ok");
    forced.close_graceful();
    std::size_t x=0,y=0;
    std::thread first([&]{x=forced.abort();}),second([&]{y=forced.abort();});
    first.join();second.join();
    check(x+y==2&&forced.queued()==0,"abort conservation");
    auto next=forced.restart_drained();
    check(std::get<ActorAdtMailboxV1::PollStatus>(forced.poll(old))==ActorAdtMailboxV1::PollStatus::Stale,"abort old reference");
    check(forced.try_send(next,Wire::SomeOk{7})&&forced.try_send(next,Wire::None{}),"abort refunds bytes");
  }
  ActorAdtMailboxV1 c(2,1,7);auto cr=c.ref();
  check(!c.try_send(cr,y),"byte capacity");check(c.try_send(cr,x),"capacity unchanged");
  check(c.receive()==x,"none distinct from empty queue");
  ActorAdtMailboxV1 raced(3,128,1920);auto rr=raced.ref();
  std::atomic<unsigned> admitted{0};
  std::thread t1([&]{for(int i=0;i<128;++i)if(raced.try_send(rr,Wire::SomeOk{i}))++admitted;});
  std::thread t2([&]{for(int i=0;i<128;++i)if(raced.try_send(rr,Wire::SomeOk{128+i}))++admitted;});
  t1.join();t2.join();check(admitted==128&&raced.queued()==128,"concurrent credit accounting");
  bool seen[256]={};unsigned received=0;
  while(auto item=raced.receive()){
    auto n=std::get<Wire::SomeOk>(*item).value;
    check(n>=0&&n<256&&!seen[n],"duplicate or foreign payload");seen[n]=true;++received;
  }
  check(received==128&&raced.queued()==0,"delivery accounting");
  history::run([]{return NativeHistoryAdapter{};});
  std::cout<<"FORGE_ADT_NATIVE_MAILBOX_PASS|concurrent_attempts=256|admitted=128|guest=no\n";
}
