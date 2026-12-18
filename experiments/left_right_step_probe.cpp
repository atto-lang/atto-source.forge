// HOST ONLY: fixed slots, scalar copy-out, one externally serialized writer.
// The writer's step() never waits for a reader; scheduler notification is separate.
#include <array>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <thread>

struct Snapshot { uint64_t value, inverse; };
template<size_t N> class Store {
    struct alignas(64) Slot { std::atomic<uint64_t> ticket{0}; };
    std::array<Slot,N> slots{};
    Snapshot copies[2]{{0,~uint64_t{0}},{0,~uint64_t{0}}};
    std::atomic<unsigned> active{0};
    // Writer-only state; exactly one writer, including all progress calls.
    bool pending=false;
    unsigned old=0;
    size_t cursor=0;
    uint64_t observed=0, value=0;
    bool watching=false;
public:
    enum class Progress { idle, waiting, complete };
    template<class F> bool read(size_t id,F callback) {
        if(id>=N) return false;
        auto &ticket=slots[id].ticket;
        auto t=ticket.load();
        if((t&1)||t>=UINT64_MAX-1||!ticket.compare_exchange_strong(t,t+1)) return false;
        struct Release { std::atomic<uint64_t>& slot; uint64_t next; ~Release(){slot.store(next);} } release{ticket,t+2};
        Snapshot snap=copies[active.load()];
        callback(snap); // copy only; no reference to backing storage
        return true;
    }
    bool publish(uint64_t v) {
        if(pending) return false;
        old=active.load(); value=v; cursor=0; watching=false;
        copies[1-old]={v,~v}; active.store(1-old); pending=true;
        return true;
    }
    Progress step() {
        if(!pending) return Progress::idle;
        while(cursor<N) {
            if(!watching){ observed=slots[cursor].ticket.load(); watching=true; }
            if((observed&1)&&slots[cursor].ticket.load()==observed) return Progress::waiting;
            ++cursor; watching=false;
        }
        copies[old]={value,~value}; pending=false;
        return Progress::complete;
    }
};
int main(){
    using P=Store<4>::Progress;
    Store<4> s;
    std::atomic<bool> held{false}, release{false};
    std::thread reader([&]{assert(s.read(0,[&](Snapshot v){assert(v.value==0);held.store(true);while(!release.load())std::this_thread::yield();assert(v.inverse==~v.value);}));});
    while(!held.load())std::this_thread::yield();
    assert(s.publish(1));assert(!s.publish(2));
    for(int i=0;i<1000;i++)assert(s.step()==P::waiting);
    assert(!s.read(0,[](Snapshot){assert(false);}));
    assert(s.read(1,[](Snapshot v){assert(v.value==1&&v.inverse==~v.value);}));
    release.store(true);reader.join();assert(s.step()==P::complete);assert(s.step()==P::idle);
    try{s.read(0,[](Snapshot){throw std::runtime_error("unwind");});assert(false);}catch(const std::runtime_error&){}
    assert(s.read(0,[](Snapshot v){assert(v.value==1);}));
    assert(!s.read(4,[](Snapshot){assert(false);}));
    std::atomic<unsigned> ready{0};std::atomic<bool> start{false};std::array<std::thread,4> threads;
    for(size_t i=0;i<4;i++)threads[i]=std::thread([&,i]{ready.fetch_add(1);while(!start.load())std::this_thread::yield();uint64_t last=0;for(int j=0;j<50000;j++)assert(s.read(i,[&](Snapshot v){assert(v.inverse==~v.value&&v.value>=last&&v.value<=10001);last=v.value;}));});
    while(ready.load()!=4)std::this_thread::yield();start.store(true);
    for(uint64_t v=2;v<=10001;v++){assert(s.publish(v));while(s.step()==P::waiting)std::this_thread::yield();}
    for(auto &t:threads)t.join();
    for(size_t i=0;i<4;i++)assert(s.read(i,[](Snapshot v){assert(v.value==10001&&v.inverse==~v.value);}));
    std::cout<<"PASS: 200000 reads, 10000 stress publications, deterministic held-reader drain, unwind and duplicate-slot rejection\n";
}
