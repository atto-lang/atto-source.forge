#include "runtime/CoverageSchedulerLifecycleV1.hpp"
#include <cstdlib>
#include <iostream>
using namespace oresforge::runtime::coverage_v1;
static void check(bool b) { if (!b) std::abort(); }
int main() {
    const Digest map{1}, session{2};
    using Policy = SchedulerLifecycle<3>;
    for (unsigned order = 0; order < 6; ++order) {
        Policy p(map,session);
        Policy::Bank a{},b{},c{};
        check(p.admit(1) && p.admit(2) && p.admit(3) && !p.admit(4));
        Policy::hit<Event::Enter>(a); Policy::hit<Event::Return>(a);
        Policy::hit<Event::Enter>(b); Policy::hit<Event::Cancel>(b);
        Policy::hit<Event::Enter>(c); Policy::hit<Event::Fault>(c);
        p.freeze(); check(!p.admit(4));
        const unsigned perm[6][3]={{0,1,2},{0,2,1},{1,0,2},{1,2,0},{2,0,1},{2,1,0}};
        Policy::Bank* banks[]={&a,&b,&c};
        LifecycleHits out{71,72,73,74,75};
        for (unsigned i=0;i<3;++i) {
            check(p.snapshot(out)==Status::Pending && out==LifecycleHits{71,72,73,74,75});
            const auto index=perm[order][i]; p.retire(index+1,*banks[index]);
        }
        check(p.snapshot(out)==Status::Complete && out==LifecycleHits{3,1,1,1,3});
        p.retire(1,a); out={71,72,73,74,75};
        check(p.snapshot(out)==Status::Pending && out==LifecycleHits{71,72,73,74,75});
    }
    Policy p(map,session); Policy::Bank bank{}; LifecycleHits out{};
    check(p.admit(1)); bank[0]=UINT32_MAX-1;
    Policy::hit<Event::Enter>(bank); Policy::hit<Event::Enter>(bank);
    p.retire(1,bank); p.freeze();
    check(p.snapshot(out)==Status::Saturated && out==LifecycleHits{UINT32_MAX,0,0,0,1});
    check(p.publish(out)==Status::Saturated && out==LifecycleHits{UINT32_MAX,0,0,0,1});
    out={71,72,73,74,75};
    check(p.publish(out)==Status::Pending && out==LifecycleHits{71,72,73,74,75});
    check(p.snapshot(out)==Status::Saturated && out==LifecycleHits{UINT32_MAX,0,0,0,1});
    Policy failed(map,session); Policy::Bank clean{};
    check(failed.admit(1)); failed.invalidate(); failed.retire(1,clean); failed.freeze();
    out={71,72,73,74,75};
    check(failed.failed() && !failed.admit(2));
    check(failed.snapshot(out)==Status::Pending && out==LifecycleHits{71,72,73,74,75});
    Policy invalid(map,session); invalid.retire(99,bank);
    check(!invalid.admit(1)); invalid.freeze();
    check(invalid.snapshot(out)==Status::Pending);
    std::cout << "6 retirement orders, sticky failure, full-width saturation and disabled empty storage passed\n";
}
