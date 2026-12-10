#include "compiler/native_stack_envelope.hpp"
#include "compiler/native_stack_budget.hpp"
#include <array>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
namespace env=oresforge::calls::stack_envelope;
namespace budget=oresforge::calls::stack_budget;
static void require(bool condition) { if(!condition) throw std::runtime_error("reference mismatch"); }
static std::size_t round16(std::size_t n) { while(n%16) ++n; return n; }
// Independent enumeration of every bounded call path, not a DP table.
static std::size_t path_max(const std::vector<env::Frame>& g,std::size_t f,std::size_t depth,bool omit_outgoing=false) {
    if(!depth) return 8;
    const auto& frame=g.at(f);
    const auto own=16+round16(72+8*frame.nodes);
    auto best=own;
    for(auto child:frame.calls) {
        std::size_t raw=0;
        for(std::size_t i=4;i<g.at(child).args;++i) raw+=8;
        best=std::max(best,own+(omit_outgoing?0:round16(raw))+path_max(g,child,depth-1,omit_outgoing));
    }
    return best;
}
int main() {
    std::uint64_t cases=0,mutants=0,arithmetic=0,denials=0;
    for(unsigned n=1;n<=256;++n) { require(env::frame_bytes(n)==16+round16(72+8*n)); ++arithmetic; }
    for(unsigned a=0;a<=8;++a) { require(env::outgoing_bytes(a)==round16(a>4?8*(a-4):0)); ++arithmetic; }
    for(unsigned mask=0;mask<16;++mask)
    for(auto n0:{2u,3u,255u,256u}) for(auto n1:{2u,3u,255u,256u})
    for(unsigned a0=0;a0<=8;++a0) for(unsigned a1=0;a1<=8;++a1) {
        std::vector<env::Frame> graph{{n0,a0,{}},{n1,a1,{}}};
        for(unsigned i=0;i<2;++i) for(unsigned j=0;j<2;++j) if(mask&(1u<<(2*i+j))) graph[i].calls.push_back(j);
        for(unsigned d=1;d<=5;++d) for(unsigned entry=0;entry<2;++entry) {
            const auto expected=32+path_max(graph,entry,d);
            require(env::bound(graph,entry,d)==expected);
            mutants+=32+path_max(graph,entry,d,true)!=expected;
            ++cases;
        }
    }
    auto deny=[&](auto action){try { action(); } catch(const std::invalid_argument&) {++denials;return;} throw std::runtime_error("missing denial");};
    deny([]{(void)env::frame_bytes(0);});deny([]{(void)env::frame_bytes(257);});deny([]{(void)env::frame_bytes(512);});deny([]{(void)env::outgoing_bytes(9);});
    deny([]{(void)env::bound({},0);});deny([]{(void)env::bound({{1,0,{}}},1);});deny([]{(void)env::bound({{1,0,{}}},0,0);});deny([]{(void)env::bound({{1,0,{}}},0,129);});
    deny([]{(void)env::bound({{1,0,{1}}},0);});deny([]{(void)env::bound({{1,0,{0,0}}},0);});deny([]{(void)env::bound(std::vector<env::Frame>(65,{1,0,{}}),0);});
    const std::array<std::size_t,8> vals{0,1,8,16,2176,262144,std::numeric_limits<std::size_t>::max()-1,std::numeric_limits<std::size_t>::max()};
    unsigned budgets=0;
    for(auto e:vals) for(auto b:vals) for(auto r:vals) {
        const auto result=budget::assess(e,b,r);
        const bool expected=r<=b && e<=b-r;
        require((result.status==budget::Status::fits)==expected);
        require(result.remaining_bytes==(r>b?0:b-r));
        if(r>b) require(result.status==budget::Status::reserve_exceeds_budget);
        else if(!expected) require(result.status==budget::Status::envelope_exceeds_remaining);
        ++budgets;
    }
    require(cases==207360&&arithmetic==265&&budgets==512&&denials==11&&mutants>0);
    std::cout<<"path_cases="<<cases<<" arithmetic="<<arithmetic<<" budget_cases="<<budgets<<" invalid_denials="<<denials<<" omitted_outgoing_mutant="<<mutants<<'\n';
}
