// Standalone benchmark, no timing threshold. End-to-end same-owner round trip.
// Clock reads are included in sampled latency, but excluded from the throughput loop.
// Construction, sample storage and output are outside measured intervals.
// Linux-only: count replaceable C++ new calls in both measured loops (not malloc,
// OS allocation or startup); report pump object size and process-wide peak RSS,
// not per-actor heap size. Every operation checks the delivered value.
#include "OwnerCompletionPump.hpp"
#include <algorithm>
#include <atomic>
#include <new>
#include <sys/resource.h>
#include <array>
#include <chrono>
#include <cstdlib>
#include <cstdint>
#include <iostream>
using namespace oreslang::runtime;
using namespace std::chrono_literals;
using Clock=std::chrono::steady_clock;
namespace {
std::atomic<std::size_t> calls{0};
void* allocate(std::size_t n) {
    calls.fetch_add(1,std::memory_order_relaxed);
    if(auto p=std::malloc(n?n:1))return p;
    throw std::bad_alloc();
}
void* aligned_allocate(std::size_t n,std::size_t a) {
    calls.fetch_add(1,std::memory_order_relaxed);
    void* p=nullptr;
    if(posix_memalign(&p,a,n?n:1)==0)return p;
    throw std::bad_alloc();
}
void check(bool ok){if(!ok)std::abort();}
}
void* operator new(std::size_t n){return allocate(n);}
void* operator new[](std::size_t n){return allocate(n);}
void* operator new(std::size_t n,std::align_val_t a){return aligned_allocate(n,static_cast<std::size_t>(a));}
void* operator new[](std::size_t n,std::align_val_t a){return aligned_allocate(n,static_cast<std::size_t>(a));}
void operator delete(void* p) noexcept{std::free(p);}
void operator delete[](void* p) noexcept{std::free(p);}
void operator delete(void* p,std::size_t) noexcept{std::free(p);}
void operator delete[](void* p,std::size_t) noexcept{std::free(p);}
void operator delete(void* p,std::align_val_t) noexcept{std::free(p);}
void operator delete[](void* p,std::align_val_t) noexcept{std::free(p);}
void operator delete(void* p,std::size_t,std::align_val_t) noexcept{std::free(p);}
void operator delete[](void* p,std::size_t,std::align_val_t) noexcept{std::free(p);}
template<std::size_t N> void bench(){
    using P=OwnerCompletionPump<N>;P p;
    std::uint64_t observed=0;
    auto cycle=[&](std::uint64_t value){
        auto t=p.reserve();check(t.has_value());check(p.complete(*t,value));
        check(p.run_one(0ms,[&](auto v){observed=v;})==P::Result::ran);
        check(observed==value);
    };
    constexpr std::size_t rounds=200000,samples=20000;
    for(std::size_t i=0;i<32768;++i)cycle(i);
    const auto alloc_before=calls.load(std::memory_order_relaxed);
    const auto start=Clock::now();
    for(std::size_t i=0;i<rounds;++i)cycle(i);
    const auto elapsed=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
    std::array<std::int64_t,samples> times{};
    for(std::size_t i=0;i<samples;++i){
        const auto t=Clock::now();cycle(i);
        times[i]=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-t).count();
    }
    const auto alloc_delta=calls.load(std::memory_order_relaxed)-alloc_before;
    check(alloc_delta==0);
    std::sort(times.begin(),times.end());
    const auto percentile=[&](std::size_t pctl){return times[(samples*pctl+99)/100-1];};
    check(elapsed>0&&times.front()>=0);
    p.seal();check(p.run_one(0ms,[](auto){check(false);})==P::Result::drained);
    rusage usage{};check(getrusage(RUSAGE_SELF,&usage)==0&&usage.ru_maxrss>0);
    std::cout<<"NATIVE_OWNER_BENCH capacity="<<N<<" rounds="<<rounds<<" elapsed_ns="<<elapsed
             <<" throughput_ops_s="<<(static_cast<double>(rounds)*1e9/static_cast<double>(elapsed))
             <<" measured_cpp_new_calls="<<alloc_delta<<" pump_object_bytes="<<sizeof(P)
             <<" process_peak_rss_kib="<<usage.ru_maxrss
             <<" samples="<<samples<<" p50_ns="<<percentile(50)<<" p95_ns="<<percentile(95)
             <<" p99_ns="<<percentile(99)<<" max_ns="<<times.back()<<"\n";
}
int main(){
    // Validate both ordinary and over-aligned allocation probes outside the timed workload.
    const auto before=calls.load(std::memory_order_relaxed);
    void* (*volatile alloc)(std::size_t)=::operator new;
    void* (*volatile align_alloc)(std::size_t,std::align_val_t)=::operator new;
    auto a=alloc(8);auto b=align_alloc(64,std::align_val_t{64});
    check(a&&b&&calls.load(std::memory_order_relaxed)==before+2);
    ::operator delete(a);::operator delete(b,std::align_val_t{64});
    bench<1>();bench<8>();bench<64>();std::cout<<"NATIVE_OWNER_BENCH_PASS capacities=3 rounds=600000 samples=60000\n";}
