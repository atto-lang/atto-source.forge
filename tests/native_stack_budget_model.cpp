#include "native_stack_budget.hpp"
#include <cstdint>
#include <iostream>
#include <limits>
#include <vector>
using namespace oresforge::calls::stack_budget;
namespace {
void require(bool ok) { if (!ok) throw std::runtime_error("budget oracle mismatch"); }
void check(std::size_t e, std::size_t b, std::size_t r) {
    // Independent wide-integer oracle; no unsigned wrap in the sum.
    const auto sum = static_cast<unsigned __int128>(e) + r;
    const bool fits = sum <= b;
    const auto got = assess(e,b,r);
    require(got.envelope_bytes == e && got.budget_bytes == b && got.reserve_bytes == r);
    require(got.remaining_bytes == (r > b ? 0 : b-r));
    require((got.status == Status::fits) == fits);
    require((got.status == Status::reserve_exceeds_budget) == (r>b));
    bool accepted = false;
    try { (void)require_fit(e,b,r); accepted = true; }
    catch (const std::runtime_error&) {}
    require(accepted == fits);
}
}
int main() {
    std::uint64_t cases=0;
    for (std::size_t e=0;e<=63;++e)
        for (std::size_t b=0;b<=63;++b)
            for (std::size_t r=0;r<=63;++r) { check(e,b,r); ++cases; }
    constexpr auto m=std::numeric_limits<std::size_t>::max();
    const std::vector<std::size_t> boundary{0,1,7,8,31,32,127,128,16424,
        262143,262144,262145,278567,278568,278569,m/2,m/2+1,m-1,m};
    for(auto e:boundary) for(auto b:boundary) for(auto r:boundary) {check(e,b,r);++cases;}
    require(cases==269003);
    require(assess(128,262144,4096).status==Status::fits);
    require(assess(278568,262144,0).status==Status::envelope_exceeds_remaining);
    require(assess(1,0,1).status==Status::reserve_exceeds_budget);
    require(assess(m,m,1).status==Status::envelope_exceeds_remaining);
    std::cout<<"FORGE_STACK_BUDGET_PASS cases="<<cases<<" controls=4\n";
}
