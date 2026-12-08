// Bounded observed-history checker, trusted native host primitive only.
#include "atto/checked_atomic_i64_v1.hpp"
#include <array>
#include <atomic>
#include <barrier>
#include <bit>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <thread>
using namespace atto::forge;
using Cell=CheckedAtomicI64CellV1;
using Status=AtomicStatus;
using Receipt=AtomicReceipt;
constexpr i64 lo=std::numeric_limits<i64>::min(),hi=std::numeric_limits<i64>::max();
enum class Op { load,store,swap,cas,add,sub,land,lor,lxor };
struct Request { Op op; i64 a=0,b=0; int order=4,fail=4; };
struct Event { Request req; unsigned begin=0,end=0; Receipt result{Status::ok,0}; };
using History=std::array<Event,6>;
static void require(bool v,const char* why){if(!v){std::cerr<<why<<'\n';std::abort();}}
// Independent unsigned arithmetic/sign-bit oracle, not the implementation helpers.
static Receipt step(i64& state,const Request& q){
  const auto old=state;
  const bool rmw=q.order>=0&&q.order<=4;
  constexpr std::array<unsigned,5> failure_mask{1,3,1,3,19};
  bool permitted=rmw;
  if(q.op==Op::load)permitted=q.order==0||q.order==1||q.order==4;
  if(q.op==Op::store)permitted=q.order==0||q.order==2||q.order==4;
  if(q.op==Op::cas)permitted=rmw&&q.fail>=0&&q.fail<=4&&
    ((failure_mask[static_cast<unsigned>(q.order)]>>static_cast<unsigned>(q.fail))&1U);
  if(!permitted)return {Status::invalid_order,0};
  const u64 x=std::bit_cast<u64>(old),y=std::bit_cast<u64>(q.a);
  switch(q.op){
    case Op::load:break;
    case Op::store:state=q.a;return {Status::ok,0};
    case Op::swap:state=q.a;break;
    case Op::cas:if(old!=q.a)return {Status::mismatch,old};state=q.b;break;
    case Op::add:case Op::sub:{
      const bool sub=q.op==Op::sub;const u64 z=sub?x-y:x+y;
      const bool sx=x>>63,sy=y>>63,sz=z>>63;
      if((sub?sx!=sy:sx==sy)&&sx!=sz)return {Status::overflow,0};
      state=std::bit_cast<i64>(z);break;
    }
    case Op::land:state=std::bit_cast<i64>(x&y);break;
    case Op::lor:state=std::bit_cast<i64>(x|y);break;
    case Op::lxor:state=std::bit_cast<i64>(x^y);break;
  }
  return {Status::ok,old};
}
static Receipt invoke(Cell& c,const Request& q){
  switch(q.op){
    case Op::load:return c.load(q.order);
    case Op::store:return {c.store(q.a,q.order),0};
    case Op::swap:return c.swap(q.a,q.order);
    case Op::cas:return c.compare_exchange(q.a,q.b,q.order,q.fail);
    case Op::add:return c.fetch_add(q.a,q.order);
    case Op::sub:return c.fetch_sub(q.a,q.order);
    case Op::land:return c.fetch_and(q.a,q.order);
    case Op::lor:return c.fetch_or(q.a,q.order);
    case Op::lxor:return c.fetch_xor(q.a,q.order);
  }
  std::abort();
}
static bool same(Receipt a,Receipt b){return a.status==b.status&&a.observed==b.observed;}
static bool linearizable(const History& h,i64 initial,i64 final,unsigned& visits){
  std::array<unsigned,6> pred{};
  for(unsigned i=0;i<6;++i){
    require(h[i].begin<h[i].end,"malformed interval");
    for(unsigned j=0;j<6;++j)if(h[j].end<h[i].begin)pred[i]|=1U<<j;
  }
  auto search=[&](auto&& self,unsigned done,i64 value)->bool{
    ++visits;
    if(done==63)return value==final;
    for(unsigned i=0;i<6;++i){
      unsigned bit=1U<<i;
      if((done&bit)||(pred[i]&~done))continue;
      auto next=value;auto want=step(next,h[i].req);
      if(same(want,h[i].result)&&self(self,done|bit,next))return true;
    }
    return false;
  };
  return search(search,0,initial);
}
static void controls(){
  History h{};
  for(unsigned i=0;i<6;++i)h[i]={{Op::load},2*i,2*i+1,{Status::ok,0}};
  unsigned n=0;require(linearizable(h,0,0,n),"valid control rejected");
  h[0].req={Op::store,42};
  n=0;require(!linearizable(h,0,0,n),"lost store survived");
  h[0].req={Op::add,1};h[0].result={Status::ok,0};
  n=0;require(!linearizable(h,0,0,n),"lost increment survived");
  h[0]={{Op::load},0,1,{Status::ok,42}};
  h[1]={{Op::store,42},2,3,{Status::ok,0}};
  for(unsigned i=2;i<6;++i)h[i].result={Status::ok,42};
  n=0;require(!linearizable(h,0,42,n),"real-time order survived");
  h[0].end=4;
  n=0;require(linearizable(h,0,42,n),"overlap rejected");
  for(unsigned i=0;i<6;++i)h[i]={{Op::load},2*i,2*i+1,{Status::ok,hi}};
  h[0].req={Op::add,1};h[0].result={Status::overflow,0};
  n=0;require(linearizable(h,hi,hi,n),"overflow rejected");
  h[0].result={Status::ok,hi};
  n=0;require(!linearizable(h,hi,lo,n),"overflow wrap survived");
  std::cout<<"ORACLE_CONTROLS_PASS valid=3 mutations=4\n";
}
static void exhaustive_sequences(){
  constexpr std::array<i64,7> values{lo,lo+1,-1,0,1,hi-1,hi};
  constexpr std::array<Request,32> requests{{{Op::load,0,0,4,4},
    {Op::load,0,0,-1,4},
    {Op::load,0,0,2,4},
    {Op::store,0,0,4,4},
    {Op::store,lo,0,4,4},
    {Op::store,hi,0,4,4},
    {Op::store,17,0,1,4},
    {Op::swap,0,0,4,4},
    {Op::swap,hi,0,4,4},
    {Op::swap,17,0,5,4},
    {Op::cas,0,1,4,4},
    {Op::cas,hi,lo,4,4},
    {Op::cas,lo,hi,4,4},
    {Op::cas,0,17,0,4},
    {Op::add,1,0,4,4},
    {Op::add,-1,0,4,4},
    {Op::add,lo,0,4,4},
    {Op::add,hi,0,4,4},
    {Op::add,1,0,-1,4},
    {Op::sub,1,0,4,4},
    {Op::sub,-1,0,4,4},
    {Op::sub,lo,0,4,4},
    {Op::sub,hi,0,4,4},
    {Op::sub,1,0,5,4},
    {Op::land,lo,0,4,4},
    {Op::land,0,0,4,4},
    {Op::lor,hi,0,4,4},
    {Op::lor,-1,0,4,4},
    {Op::lxor,-1,0,4,4},
    {Op::lxor,lo,0,4,4},
    {Op::land,17,0,5,4},
    {Op::lxor,17,0,-1,4}}};
  unsigned histories=0,transitions=0;std::array<unsigned,4> statuses{};
  for(auto initial:values)for(auto a:requests)for(auto b:requests)for(auto c:requests){
    Cell cell(initial);auto state=initial;
    for(const auto& q:std::array<Request,3>{a,b,c}){
      auto expected=step(state,q);auto actual=invoke(cell,q);
      require(same(expected,actual),"sequence receipt mismatch");
      require(same(cell.load(),{Status::ok,state}),"sequence state mismatch");
      const auto status=static_cast<unsigned>(actual.status);
      require(status<statuses.size(),"sequence status invalid");++statuses[status];++transitions;
    }
    ++histories;
  }
  require(histories==229376&&transitions==688128,"sequence census");
  for(auto n:statuses)require(n>0,"sequence status coverage");
  std::cout<<"FORGE_EXHAUSTIVE_SEQUENCE_PASS histories="<<histories<<" transitions="<<transitions<<" statuses=";
  for(auto n:statuses)std::cout<<n<<',';
  std::cout<<'\n';
}
int main(){
  controls();exhaustive_sequences();
  constexpr std::array<i64,7> values{lo,lo+1,-1,0,1,hi-1,hi};
  std::uint64_t seed=0x9e3779b97f4a7c15ULL;
  auto rand=[&]{seed^=seed<<13;seed^=seed>>7;seed^=seed<<17;return seed;};
  std::array<unsigned,9> ops{};std::array<unsigned,4> statuses{};
  unsigned total_visits=0,overlaps=0;
  constexpr unsigned rounds=420;
  for(unsigned round=0;round<rounds;++round){
    i64 initial=values[round%values.size()];Cell cell(initial);History history{};
    for(auto& e:history){
      auto op=static_cast<Op>(rand()%9);auto a=values[rand()%7],b=values[rand()%7];
      int order=(round%5==0)?static_cast<int>(rand()%7)-1:4;
      int fail=(round%5==0)?static_cast<int>(rand()%7)-1:4;
      e.req={op,a,b,order,fail};++ops[static_cast<unsigned>(op)];
    }
    std::atomic<unsigned> clock{0};std::barrier gate(3);
    std::array<std::thread,3> threads;
    for(unsigned t=0;t<3;++t)threads[t]=std::thread([&,t]{
      for(unsigned i=0;i<2;++i){
        auto& e=history[2*t+i];gate.arrive_and_wait();
        e.begin=clock.fetch_add(1);e.result=invoke(cell,e.req);e.end=clock.fetch_add(1);
      }
    });
    for(auto& t:threads)t.join();
    auto final=cell.load();
    require(final.status==Status::ok,"final load failed");
    for(unsigned i=0;i<6;++i){
      const auto status=static_cast<unsigned>(history[i].result.status);
      require(status<statuses.size(),"invalid receipt status");
      ++statuses[status];
      for(unsigned j=i+1;j<6;++j)if(history[i].begin<history[j].end&&history[j].begin<history[i].end)++overlaps;
    }
    unsigned visits=0;
    if(!linearizable(history,initial,final.observed,visits)){
      std::cerr<<"nonlinearizable round="<<round<<" initial="<<initial<<" final="<<final.observed<<'\n';
      for(const auto& e:history)std::cerr<<static_cast<int>(e.req.op)<<' '<<e.req.a<<' '<<e.req.b<<' '<<e.req.order<<' '<<e.req.fail<<' '<<e.begin<<' '<<e.end<<' '<<static_cast<int>(e.result.status)<<' '<<e.result.observed<<'\n';
      return 1;
    }
    total_visits+=visits;
  }
  for(auto count:ops)require(count>0,"operation coverage drift");
  for(auto count:statuses)require(count>0,"status coverage drift");
  std::cout<<"LINEARIZABILITY_PASS histories="<<rounds<<" operations="<<rounds*6
           <<" search_nodes="<<total_visits<<" overlapping_pairs="<<overlaps<<" statuses=";
  for(auto count:statuses)std::cout<<count<<',';
  std::cout<<'\n';
}
