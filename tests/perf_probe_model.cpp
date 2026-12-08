// Independent quotient oracle and finite owner-state exploration.
// Host native evidence only; no Atto guest or JIT claim.
#include "../jit/perf_probes.hpp"
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <limits>

using namespace oresforge::jit::perf;
using I = std::int64_t;
constexpr I max_i = std::numeric_limits<I>::max();
constexpr I min_i = std::numeric_limits<I>::min();
void require(bool b) { if (!b) std::abort(); }

bool oracle(I x, I d) {
    if (x < 0 || d < 1 || d > 65536) return false;
    // d positive; q*d <= x, so independent quotient check cannot overflow.
    return (x / d) * d == x;
}
int main() {
    std::uint64_t vectors = 0;
    auto compare = [&](I x, I d) {
        require(should_sample(x,d) == oracle(x,d));
        ++vectors;
    };
    for (I d=1; d<=65536; ++d)
        for (I x : std::array<I,7>{0,1,d-1,d,d+1,max_i-1,max_i}) compare(x,d);
    for (I d : std::array<I,5>{min_i,-1,0,65537,max_i})
        for (I x : std::array<I,5>{min_i,-1,0,1,max_i}) compare(x,d);
    for (I d : std::array<I,3>{1,2,65536})
        for (I x : std::array<I,2>{min_i,-1}) compare(x,d);
    require(vectors == 458783);

    // Eight actions, all length-five traces, independent expected outcomes.
    // Check every slot after every transition, including disabled precedence.
    for (unsigned trace=0; trace<32768; ++trace) {
        ProbeCounters actual{false};
        bool enabled=false;
        std::array<std::uint64_t,7> expected{};
        unsigned code=trace;
        for (unsigned step=0; step<5; ++step, code/=8) {
            unsigned action=code%8;
            if (action<2) {
                enabled=action==0;
                actual.set_enabled(enabled);
            } else {
                const std::array<std::uint32_t,6> ids{23,29,23,30,23,30};
                const std::array<I,6> keys{42,42,43,42,42,42};
                const std::array<I,6> divs{7,7,7,7,0,0};
                unsigned k=action-2;
                Outcome want=Outcome::disabled;
                if (enabled) {
                    if (k==2 || k>=4) want=Outcome::unsampled;
                    else if (k==3) want=Outcome::unknown_probe;
                    else { want=Outcome::recorded; ++expected[k==0?0:6]; }
                }
                require(actual.record(ids[k],keys[k],divs[k])==want);
            }
            for (unsigned i=0;i<7;++i) require(actual.count(23+i)==expected[i]);
            require(actual.count(0)==0 && actual.count(30)==0);
        }
    }
    std::puts("458783 sampling vectors; 32768 owner traces; 163840 transitions passed");
}
