#include "CarrierLifetimeIdentity.hpp"
#include <cstdlib>
#include <iostream>
#include <memory>
#include <thread>
#include <vector>
using oresforge::runtime::CarrierLifetimeIdentity;
static void check(bool ok){if(!ok)std::abort();}
int main(){
    CarrierLifetimeIdentity owner,second;
    check(owner.matches_current()&&second.matches_current());
    std::unique_ptr<CarrierLifetimeIdentity> orphan;
    std::thread original([&]{orphan=std::make_unique<CarrierLifetimeIdentity>();check(orphan->matches_current());});
    original.join();
    check(!orphan->matches_current());
    constexpr unsigned threads=8,rounds=128;
    for(unsigned i=0;i<rounds;++i){
        std::vector<std::thread> workers;
        for(unsigned j=0;j<threads;++j)workers.emplace_back([&]{
            check(!owner.matches_current()&&!orphan->matches_current());
            CarrierLifetimeIdentity local,peer;
            check(local.matches_current()&&peer.matches_current());
            check(!owner.matches_current()&&!orphan->matches_current());
        });
        for(auto& worker:workers)worker.join();
    }
    check(owner.matches_current()&&!orphan->matches_current());
    std::cout<<"CARRIER_LIFETIME_PASS 1024 replacement thread lifetimes checked\n";
}
