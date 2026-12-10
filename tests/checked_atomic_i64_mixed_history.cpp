// HOST_ONLY: bounded SC history checking, not guest lowering or weak-memory proof.
#include "atto/checked_atomic_i64_v1.hpp"
#include <array>
#include <barrier>
#include <bit>
#include <cstdlib>
#include <iostream>
#include <thread>
using namespace atto::forge;
using S=AtomicStatus;
using Cell=CheckedAtomicI64CellV1;
struct Q { int op; i64 a,b; int o,f; };
struct H { Q q; int start,end; AtomicReceipt r; };
static void require(bool ok){if(!ok)std::abort();}
static AtomicReceipt run(Cell& c,Q q){
 switch(q.op){
 case 0:return c.load(q.o);case 1:return {c.store(q.a,q.o),0};
 case 2:return c.compare_exchange(q.a,q.b,q.o,q.f);
 case 3:return c.fetch_add(q.a,q.o);case 4:return c.fetch_sub(q.a,q.o);
 case 5:return c.fetch_and(q.a,q.o);case 6:return c.fetch_or(q.a,q.o);
 case 7:return c.fetch_xor(q.a,q.o);case 8:return c.swap(q.a,q.o);
 default:std::abort();}
}
// Independent unsigned-bit arithmetic oracle: never call backend checked helpers.
static AtomicReceipt step(i64& x,Q q){
 const int masks[]={1,3,1,3,19};
 bool valid=q.o>=0&&q.o<=4;
 if(q.op==0)valid=q.o==0||q.o==1||q.o==4;
 if(q.op==1)valid=q.o==0||q.o==2||q.o==4;
 if(q.op==2)valid=valid&&q.f>=0&&q.f<=4&&(masks[q.o]&(1<<q.f));
 if(!valid)return {S::invalid_order,0};
 const i64 old=x;
 switch(q.op){
 case 0:break;case 1:x=q.a;return {S::ok,0};
 case 2:if(x!=q.a)return {S::mismatch,x};x=q.b;break;
 case 3:case 4:{
   const u64 a=static_cast<u64>(x),b=static_cast<u64>(q.a),z=q.op==3?a+b:a-b;
   const bool sa=a>>63,sb=b>>63,sz=z>>63;
   if((q.op==3?sa==sb:sa!=sb)&&sa!=sz)return {S::overflow,0};
   x=std::bit_cast<i64>(z);break;
 }
 case 5:x&=q.a;break;case 6:x|=q.a;break;case 7:x^=q.a;break;case 8:x=q.a;break;
 default:std::abort();}
 return {S::ok,old};
}
using History=std::array<H,9>;
static bool search(const History& h,unsigned mask,i64 x,i64 final){
 if(mask==511)return x==final;
 for(unsigned i=0;i<h.size();++i){
   const unsigned bit=1u<<i;if(mask&bit)continue;
   bool ready=true;for(unsigned j=0;j<h.size();++j)if(!(mask&(1u<<j))&&h[j].end<h[i].start)ready=false;
   if(!ready)continue;
   i64 next=x;const auto r=step(next,h[i].q);
   if(r.status==h[i].r.status&&r.observed==h[i].r.observed&&search(h,mask|bit,next,final))return true;
 }
 return false;
}
int main(){
 const std::array<i64,9> values{INT64_MIN,INT64_MIN+1,-2,-1,0,1,2,INT64_MAX-1,INT64_MAX};
 uint32_t seed=0x5deece66;auto rnd=[&](unsigned n){seed=seed*1664525u+1013904223u;return seed%n;};
 unsigned overlap=0;std::array<unsigned,4> counts{};
 for(unsigned round=0;round<192;++round){
   const i64 initial=values[round%values.size()];Cell c(initial);History h{};
   for(unsigned k=0;k<h.size();++k){h[k].q={static_cast<int>((round+k)%9),values[rnd(9)],values[rnd(9)],static_cast<int>(rnd(7))-1,static_cast<int>(rnd(7))-1};if(round>=96)h[k].q.o=h[k].q.f=4;}
   std::atomic<int> clock{0};std::barrier gate(3);std::array<std::thread,3> workers;
   for(unsigned id=0;id<3;++id)workers[id]=std::thread([&,id]{for(unsigned j=0;j<3;++j){auto& e=h[id*3+j];gate.arrive_and_wait();e.start=clock.fetch_add(1);e.r=run(c,e.q);e.end=clock.fetch_add(1);}});
   for(auto& w:workers)w.join();
   unsigned stamps=0;bool overlaps=false;
   for(unsigned i=0;i<h.size();++i){const auto& e=h[i];require(e.start>=0&&e.start<e.end&&e.end<18);const unsigned bits=(1u<<e.start)|(1u<<e.end);require(!(stamps&bits));stamps|=bits;
     for(unsigned j=i+1;j<h.size();++j)overlaps|=e.start<h[j].end&&h[j].start<e.end;
     ++counts[static_cast<unsigned>(e.r.status)];}
   require(stamps==(1u<<18)-1);overlap+=overlaps;
   const i64 final=c.load().observed;require(search(h,0,initial,final));
   // A wrong status/receipt pair must be impossible; not an implementation mutant.
   h[0].r={S::invalid_order,1};require(!search(h,0,initial,final));
 }
 std::cout<<"PASS histories=192 operations=1728 corrupted=192 overlap="<<overlap<<" statuses=";for(auto n:counts)std::cout<<n<<',';std::cout<<'\n';
}
