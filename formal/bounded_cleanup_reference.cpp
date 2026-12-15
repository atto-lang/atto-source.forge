// HOST_REFERENCE_ONLY: trusted graph/effect/fuel facts; not compiler integration.
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <vector>
#include <algorithm>
struct Edge { unsigned to, decrement, minimum, calls, overhead; };
struct Node { unsigned rank, frame, work; bool proved; std::vector<Edge> edges; };
struct Cost { uint64_t stack, work; };
constexpr uint64_t over = UINT64_C(4294967296);
uint64_t plus(uint64_t a,uint64_t b){return a>=over||b>=over||a>over-b?over:a+b;}
uint64_t times(uint64_t a,uint64_t b){return a&&b>over/a?over:a*b;}
Cost bound(const std::vector<Node>& g,unsigned root,unsigned fuel,unsigned sb,unsigned wb){
    if(g.empty()||g.size()>64||root>=g.size()||fuel>32)throw std::invalid_argument("shape");
    for(const auto& n:g){
        if(!n.proved||!n.work||n.rank>=g.size()||n.edges.size()>64)throw std::invalid_argument("node");
        for(const auto& e:n.edges)if(e.to>=g.size()||!e.calls||e.minimum>32||e.decrement>e.minimum||(!e.decrement&&g[e.to].rank>=n.rank))throw std::invalid_argument("edge");
    }
    std::array<std::array<Cost,64>,33> dp{};
    for(unsigned k=0;k<=fuel;++k)for(unsigned rank=0;rank<g.size();++rank)for(unsigned i=0;i<g.size();++i){
        const auto& n=g[i];if(n.rank!=rank)continue;
        uint64_t nested=0,work=n.work;
        for(const auto& e:n.edges)if(k>=e.minimum){const auto c=dp[k-e.decrement][e.to];nested=std::max(nested,plus(e.overhead,c.stack));work=plus(work,times(e.calls,c.work));}
        dp[k][i]={plus(n.frame,nested),work};
    }
    auto c=dp[fuel][root];if(c.stack>sb||c.work>wb)throw std::runtime_error("budget");return c;
}
int main(){
    unsigned comparisons=0,denials=0;
    for(unsigned mask=0;mask<81;++mask)for(unsigned same=0;same<2;++same)for(unsigned w=0;w<4;++w){
        std::vector<Node> g={{1,1+(w&1),1,true,{}},{0,1+((w>>1)&1),2,true,{}}};unsigned x=mask;
        for(unsigned i=0;i<2;++i)for(unsigned j=0;j<2;++j){unsigned v=x%3;x/=3;if(v)g[i].edges.push_back({j,1,1,v,1});}
        if(same)g[0].edges.push_back({1,0,0,1,2});
        const auto walk=[&](auto&& self,unsigned i,unsigned k,uint64_t base)->Cost{
            Cost out{base+g[i].frame,g[i].work};for(auto e:g[i].edges)if(k>=e.minimum)for(unsigned j=0;j<e.calls;++j){auto c=self(self,e.to,k-e.decrement,base+g[i].frame+e.overhead);out.stack=std::max(out.stack,c.stack);out.work+=c.work;}return out;
        };
        for(unsigned r=0;r<2;++r)for(unsigned k=0;k<=3;++k){auto a=walk(walk,r,k,0),b=bound(g,r,k,a.stack,a.work);assert(a.stack==b.stack&&a.work==b.work);++comparisons;
            for(unsigned cut=0;cut<2;++cut){bool rejected=false;try{(void)bound(g,r,k,a.stack-(cut==0),a.work-(cut==1));}catch(const std::runtime_error&){rejected=true;}assert(rejected);++denials;}
        }
    }
    const unsigned M=UINT32_MAX;
    assert(bound({{0,M,M,true,{}}},0,0,M,M).work==M);
    bool rejected=false;try{(void)bound({{0,1,M,true,{{0,1,1,2,1}}}},0,1,M,M);}catch(const std::runtime_error&){rejected=true;}assert(rejected);
    rejected=false;try{(void)bound({{0,1,1,true,{{0,0,0,1,1}}}},0,0,M,M);}catch(const std::invalid_argument&){rejected=true;}assert(rejected);
    rejected=false;try{(void)bound({{0,1,1,true,{{0,1,0,1,1}}}},0,0,M,M);}catch(const std::invalid_argument&){rejected=true;}assert(rejected);
    auto deep=bound({{0,1,1,true,{{0,1,1,1,1}}}},0,32,M,M);assert(deep.stack==65&&deep.work==33);
    std::printf("comparisons=%u budget_denials=%u boundary_controls=5\n",comparisons,denials);
}
