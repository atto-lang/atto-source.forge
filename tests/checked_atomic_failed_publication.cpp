// Host-only failed-operation publication witness; Forge strengthens orders to SC.
#include "atto/checked_atomic_i64_v1.hpp"
#include <array>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <thread>
using namespace atto::forge;
using Cell=CheckedAtomicI64CellV1;
static void require(bool b,const char* why){if(!b){std::cerr<<why<<'\n';std::abort();}}
static i64 read(Cell& c,int order){auto r=c.load(order);require(r.status==AtomicStatus::ok,"load");return r.observed;}
static void write(Cell& c,i64 v){require(c.store(v,2)==AtomicStatus::ok,"store");}
static void await(Cell& c,i64 target,int order){
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
    for(;;){auto v=read(c,order);require(v<=target,"sequence overshoot");if(v==target)return;
        require(std::chrono::steady_clock::now()<deadline,"timeout");std::this_thread::yield();}
}
static void await_mismatch(Cell& c,i64 target){
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
    for(;;){auto r=c.compare_exchange(-1,0,3,1);require(r.status==AtomicStatus::mismatch&&r.observed<=target,"CAS mismatch receipt");if(r.observed==target)return;
        require(std::chrono::steady_clock::now()<deadline,"timeout");std::this_thread::yield();}
}
static void run(unsigned kind,const char* label){
    constexpr i64 rounds=10000;constexpr u64 mask=0x9e3779b97f4a7c15ULL;
    Cell ready(0),ack(0);std::array<u64,2> data{};
    std::thread p([&]{for(i64 i=1;i<=rounds;++i){await(ack,i-1,1);u64 v=static_cast<u64>(i)*mask;data[0]=v;data[1]=~v;write(ready,i);}});
    std::thread c([&]{for(i64 i=1;i<=rounds;++i){
        if(kind==2)await_mismatch(ready,i);
        else{
            await(ready,i,0); // SC in this implementation: not an isolated weak-order overflow test.
            auto r=kind==0?ready.fetch_add(std::numeric_limits<i64>::max(),1):ready.fetch_sub(std::numeric_limits<i64>::min(),3);
            require(r.status==AtomicStatus::overflow&&r.observed==0,"overflow receipt");
        }
        u64 v=static_cast<u64>(i)*mask;require(data[0]==v&&data[1]==~v,"stale payload");
        require(read(ready,0)==i,"failed operation published");write(ack,i);
    }});
    p.join();c.join();require(read(ready,4)==rounds&&read(ack,4)==rounds,"final handshake");
    std::cout<<"PASS mode="<<label<<" rounds="<<rounds<<'\n';
}
int main(){run(0,"add_overflow_acquire");run(1,"sub_overflow_acq_rel");run(2,"cas_mismatch_acquire");}
