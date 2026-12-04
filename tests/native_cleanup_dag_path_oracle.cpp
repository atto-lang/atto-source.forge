// Independent path enumeration for the actual host cleanup DAG analyzer.
// Geometry is repeated independently from the documented x86-64 ABI, not
// computed through production frame_bytes/outgoing_bytes or bound.
#include "../compiler/native_cleanup_dag_bound.hpp"
#include <array>
#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <limits>
using namespace oresforge::calls::stack_envelope;
static void check(bool b){if(!b)std::abort();}
static std::size_t align16(std::size_t n){return (n+15)&~std::size_t(15);}
static std::size_t frame(std::size_t n){return 16+align16(72+8*n);}
static std::size_t outgoing(std::size_t n){return align16(n>4?8*(n-4):0);}
int main(){
    unsigned cases=0, budget_denials=0, paths=0;
    std::array<unsigned,4> perm{0,1,2,3};
    do {
      for(unsigned mask=0;mask<64;++mask) for(unsigned variant=0;variant<16;++variant){
        std::vector<Frame> graph(4);
        for(unsigned i=0;i<4;++i){
          graph[i].nodes=(variant&(1u<<i))?256:4+i;
          graph[i].args=(variant&(1u<<i))?8:i;
        }
        unsigned bit=0;
        for(unsigned i=0;i<4;++i)for(unsigned j=i+1;j<4;++j,++bit)
          if(mask&(1u<<bit))graph[perm[i]].calls.push_back(perm[j]);
        for(unsigned root=0;root<4;++root){
          std::size_t peak=0;
          auto walk=[&](auto&& self,unsigned i,std::size_t total)->void{
            total+=frame(graph[i].nodes);
            peak=std::max(peak,total);++paths;
            for(auto j:graph[i].calls)self(self,static_cast<unsigned>(j),total+outgoing(graph[j].args));
          };
          walk(walk,root,32);
          check(acyclic_cleanup_bound(graph,root,peak)==peak);
          check(acyclic_cleanup_bound(graph,root,std::numeric_limits<std::size_t>::max())==peak);
          bool denied=false;
          try{(void)acyclic_cleanup_bound(graph,root,peak-1);}catch(const std::runtime_error&){denied=true;}
          check(denied);++cases;++budget_denials;
        }
      }
    }while(std::next_permutation(perm.begin(),perm.end()));
    // Even unreachable malformed inventories must fail closed; a disconnected
    // valid cycle is irrelevant to a selected root's acyclic envelope.
    std::vector<Frame> g{{1,0,{}},{1,0,{1}}};
    check(acyclic_cleanup_bound(g,0,128)==128);
    bool cycle=false;try{(void)acyclic_cleanup_bound(g,1,4096);}catch(const std::invalid_argument&){cycle=true;}
    check(cycle);
    unsigned malformed=0;
    for(auto bad:std::array<Frame,4>{Frame{0,0,{}},Frame{257,0,{}},Frame{1,9,{}},Frame{1,0,{2}}}){
      g[1]=bad;bool rejected=false;
      try{(void)acyclic_cleanup_bound(g,0,4096);}catch(const std::invalid_argument&){rejected=true;}
      check(rejected);++malformed;
    }
    check(cases==98304&&budget_denials==cases&&malformed==4);
    std::printf("CLEANUP_DAG_PATH_ORACLE_PASS cases=%u budget_denials=%u paths=%u malformed=%u\n",cases,budget_denials,paths,malformed);
}
