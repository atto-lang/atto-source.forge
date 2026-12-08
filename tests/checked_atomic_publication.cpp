// Trusted host only. All admitted order requests currently strengthen to SC.
#include "atto/checked_atomic_i64_v1.hpp"
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <thread>
using namespace atto::forge;
using C=CheckedAtomicI64CellV1;
static void require(bool b,const char* msg){if(!b){std::cerr<<msg<<'\n';std::abort();}}
static i64 read(C& c,int o){auto r=c.load(o);require(r.status==AtomicStatus::ok,"load");return r.observed;}
static void write(C& c,i64 v,int o){require(c.store(v,o)==AtomicStatus::ok,"store");}
static void run(int publish,int observe,const char* label){
 constexpr i64 rounds=4096;C data(0),ready(0),ack(0);
 const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(15);
 auto await=[&](C& c,i64 target){for(;;){auto x=read(c,observe);require(x<=target,"sequence overshoot");if(x==target)return;require(std::chrono::steady_clock::now()<deadline,"deadline");std::this_thread::yield();}};
 std::thread p([&]{for(i64 i=1;i<=rounds;++i){await(ack,i-1);write(data,-17*i,0);write(ready,i,publish);}});
 std::thread c([&]{for(i64 i=1;i<=rounds;++i){await(ready,i);require(read(data,0)==-17*i,"stale payload");write(ack,i,publish);}});
 p.join();c.join();require(read(ack,4)==rounds,"final ack");
 std::cout<<"FORGE_PUBLICATION_PASS mode="<<label<<" rounds="<<rounds<<'\n';
}
int main(){run(2,1,"release_acquire");run(4,4,"seq_cst");}
