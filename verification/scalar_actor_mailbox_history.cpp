#include "runtime/scalar_actor.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <barrier>
#include <cstdint>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>
using Actor=oresforge::runtime::ScalarActor;
static void check(bool ok){if(!ok)throw std::runtime_error("scalar mailbox history mismatch");}
static std::atomic<bool> entered=false,release=false,fail=false;
static void init(OresActorI64Heap* h,std::uint64_t d,std::uint64_t e){ores_actor_i64_heap_field_init_mutable(h,d,e,0,0);}
static std::int64_t handle(OresActorI64Heap*,std::uint64_t,std::uint64_t,std::int64_t msg){
 if(msg==7){entered.store(true);entered.notify_all();release.wait(false);if(fail.load())throw std::runtime_error("injected callback failure");}
 return msg;
}
enum class Op{Send,Foreign,Stop,Queued,Done,Busy};
struct Event{Op op;int value=0;unsigned begin=0,end=0;int result=-1;};
struct State{std::vector<int> queue;bool closed=false;};
static int step(State& s,Op op,int v){
 switch(op){
 case Op::Send:if(s.closed)return int(Actor::Send::Closed);if(s.queue.size()==2)return int(Actor::Send::Full);s.queue.push_back(v);return int(Actor::Send::Accepted);
 case Op::Foreign:return int(Actor::Send::Foreign);
 case Op::Stop:s.closed=true;return 0;
 case Op::Queued:return int(s.queue.size());
 case Op::Done:return 0;
 case Op::Busy:return int(Actor::Turn::Busy);
 }
 throw std::logic_error("unknown op");
}
static bool linearizable(State initial,const std::array<Event,3>& e,std::size_t queued,int probe,const std::vector<int>& drained,bool failed){
 std::array<unsigned,3> p{0,1,2};
 do{
  bool valid=true;
  for(unsigned i=0;i<3;++i)for(unsigned j=i+1;j<3;++j)if(e[p[j]].end<e[p[i]].begin)valid=false;
  if(!valid)continue;
  auto s=initial;
  for(auto k:p)if(step(s,e[k].op,e[k].value)!=e[k].result){valid=false;break;}
  if(!valid||s.queue.size()!=queued||step(s,Op::Send,99)!=probe)continue;
  if(failed ? drained.empty() : s.queue==drained)return true;
 }while(std::next_permutation(p.begin(),p.end()));
 return false;
}
static void mutations(){
 State initial;
 auto accepted=int(Actor::Send::Accepted),closed=int(Actor::Send::Closed),busy=int(Actor::Turn::Busy);
 const std::array<Event,3> order{{{Op::Stop,0,0,1,0},{Op::Send,11,2,3,accepted},{Op::Busy,0,4,5,busy}}};
 check(!linearizable(initial,order,1,closed,{11},false));
 auto ok=order;ok[0].begin=2;ok[0].end=3;ok[1].begin=0;ok[1].end=1;
 check(linearizable(initial,ok,1,closed,{11},false));
 auto premature=ok;premature[2].op=Op::Done;premature[2].result=1;
 check(!linearizable(initial,premature,1,closed,{11},false));
 check(!linearizable(initial,ok,1,closed,{11},true));
 check(!linearizable(initial,ok,1,closed,{},false));
}
int main(){
 mutations();
 constexpr std::array<std::array<Op,3>,8> scenarios{{
 {Op::Send,Op::Send,Op::Stop},{Op::Send,Op::Foreign,Op::Stop},
 {Op::Stop,Op::Queued,Op::Done},{Op::Send,Op::Send,Op::Queued},
 {Op::Busy,Op::Stop,Op::Send},{Op::Foreign,Op::Done,Op::Busy},
 {Op::Stop,Op::Stop,Op::Send},{Op::Send,Op::Busy,Op::Queued}}};
 unsigned histories=0,overlaps=0,failed=0,successful=0;
 for(const auto& scenario:scenarios)for(unsigned round=0;round<64;++round){
  entered=false;release=false;fail=(round%2)==0;
  Actor a(1,1,2,init,handle),peer(1,1,2,init,handle);
  auto ref=a.ref(),foreign=peer.ref();
  check(a.run_one().status==Actor::Turn::Initialized);
  check(a.try_send(ref,7)==Actor::Send::Accepted);
  State initial;
  if(round%4>=2){check(a.try_send(ref,8)==Actor::Send::Accepted);initial.queue.push_back(8);}
  Actor::Result result{};std::exception_ptr error;
  std::thread runner([&]{try{result=a.run_one();}catch(...){error=std::current_exception();}});
  entered.wait(false);
  std::atomic<unsigned> clock=0;
  std::barrier start(3);
  std::array<Event,3> events{};
  std::array<std::thread,3> workers;
  for(unsigned k=0;k<3;++k)workers[k]=std::thread([&,k]{
   auto& e=events[k];e.op=scenario[k];e.value=10+int(k);
   start.arrive_and_wait();for(unsigned j=0;j<(round+k*7)%9;++j)std::this_thread::yield();
   e.begin=clock.fetch_add(1);if((round+k)%3==0)std::this_thread::yield();
   switch(e.op){
   case Op::Send:e.result=int(a.try_send(ref,e.value));break;
   case Op::Foreign:e.result=int(a.try_send(foreign,e.value));break;
   case Op::Stop:a.stop();e.result=0;break;
   case Op::Queued:e.result=int(a.queued());break;
   case Op::Done:e.result=a.done();break;
   case Op::Busy:e.result=int(a.run_one().status);break;
   }
   e.end=clock.fetch_add(1);
  });
  for(auto& worker:workers)worker.join();
  auto q=a.queued();int probe=int(a.try_send(ref,99));bool before_done=a.done();
  release=true;release.notify_all();runner.join();
  check(!before_done);
  std::vector<int> drained;
  if(fail.load()){
   check(bool(error));try{std::rethrow_exception(error);}catch(const std::runtime_error& e){check(std::string_view(e.what())=="injected callback failure");}
   check(a.done()&&a.queued()==0&&a.frame_stack().retired());++failed;
  }else{
   check(!error&&result.status==Actor::Turn::Executed&&result.value==7);
   a.stop();
   for(unsigned j=0;j<2;++j){auto v=a.run_one();if(v.status==Actor::Turn::Stopped)break;check(v.status==Actor::Turn::Executed);drained.push_back(int(v.value));}
   check(a.done()&&a.queued()==0&&a.frame_stack().retired());++successful;
  }
  check(a.try_send(ref,3)==Actor::Send::Closed);
  check(a.try_send(foreign,3)==Actor::Send::Foreign);
  check(a.run_one().status==Actor::Turn::Stopped);
  check(linearizable(initial,events,q,probe,drained,fail.load()));
  check(peer.try_send(foreign,42)==Actor::Send::Accepted);
  check(peer.run_one().value==42);peer.stop();check(peer.done());
  for(unsigned i=0;i<3;++i)for(unsigned j=i+1;j<3;++j)if(events[i].begin<events[j].end&&events[j].begin<events[i].end)++overlaps;
  ++histories;
 }
 check(histories==512&&failed==256&&successful==256&&overlaps>0);
 std::cout<<"SCALAR_ACTOR_MAILBOX_HISTORY_PASS histories="<<histories<<" operations="<<3*histories<<" normal=256 failure=256 overlaps="<<overlaps<<" mutation_controls=4 positive_controls=1\n";
}
