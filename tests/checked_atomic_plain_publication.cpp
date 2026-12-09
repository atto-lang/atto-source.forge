// Host-only witness; Forge currently strengthens admitted orders to SC.
#include "atto/checked_atomic_i64_v1.hpp"
#include <array>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <thread>
using namespace atto::forge;
using Cell=CheckedAtomicI64CellV1;
static void require(bool b,const char* why){if(!b){std::cerr<<why<<'\n';std::abort();}}
static i64 read(Cell& c,int order){auto r=c.load(order);require(r.status==AtomicStatus::ok,"load");return r.observed;}
static void write(Cell& c,i64 v,int order){require(c.store(v,order)==AtomicStatus::ok,"store");}
static void await(Cell& c,i64 target,int order){
    const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
    for(;;){
        const auto v=read(c,order);require(v<=target,"sequence overshoot");
        if(v==target)return;
        require(std::chrono::steady_clock::now()<deadline,"publication timeout");
        std::this_thread::yield();
    }
}
static void run(int publish,int observe){
    constexpr i64 rounds=10000;
    constexpr u64 mask=0x9e3779b97f4a7c15ULL;
    Cell ready(0),ack(0);
    // No atomic payload: publication and acknowledgement are the only round synchronization.
    std::array<u64,2> data{};
    std::thread p([&]{for(i64 i=1;i<=rounds;++i){
        await(ack,i-1,observe);
        const u64 v=static_cast<u64>(i)*mask;
        data[0]=v;data[1]=~v;
        write(ready,i,publish);
    }});
    std::thread c([&]{for(i64 i=1;i<=rounds;++i){
        await(ready,i,observe);
        const u64 v=static_cast<u64>(i)*mask;
        require(data[0]==v&&data[1]==~v,"stale or inconsistent payload");
        write(ack,i,publish);
    }});
    p.join();c.join();
    require(read(ready,4)==rounds&&read(ack,4)==rounds,"final handshake");
    std::cout<<"PASS store="<<publish<<" load="<<observe<<" rounds="<<rounds<<'\n';
}
int main(){run(2,1);run(4,4);}
