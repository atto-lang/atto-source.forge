#include "../compiler/native_cleanup_dag_bound.hpp"
#include <cassert>
#include <cstdio>
using namespace oresforge::calls::stack_envelope;
int main() {
    unsigned accepted=0, denied=0, cycles=0;
    for (unsigned mask=0; mask<512; ++mask) for (unsigned weights=0; weights<8; ++weights)
      for (unsigned profile=0; profile<2; ++profile) {
        std::vector<Frame> graph(3);
        for (unsigned i=0; i<3; ++i) {
            graph[i].nodes=3+((weights>>i)&1u);
            graph[i].args=profile?4+2*i:i;
            for (unsigned j=0;j<3;++j) if(mask&(1u<<(3*i+j))) graph[i].calls.push_back(j);
        }
        for (unsigned root=0;root<3;++root) {
            bool cyclic=false;
            const auto walk=[&](auto&& self,unsigned i,unsigned visited)->std::size_t {
                if(visited&(1u<<i)){cyclic=true;return 0;}
                std::size_t nested=0;
                for(auto j:graph[i].calls) nested=std::max(nested,outgoing_bytes(graph[j].args)+self(self,j,visited|(1u<<i)));
                return frame_bytes(graph[i].nodes)+nested;
            };
            const auto expected=wrapper_bytes+walk(walk,root,0);
            if(cyclic){
                bool rejected=false;
                try{(void)acyclic_cleanup_bound(graph,root,std::numeric_limits<std::size_t>::max());}
                catch(const std::invalid_argument&){rejected=true;}
                assert(rejected);++cycles;continue;
            }
            assert(acyclic_cleanup_bound(graph,root,expected)==expected);
            assert(bound(graph,root)==expected);
            ++accepted;
            bool rejected=false;
            try{(void)acyclic_cleanup_bound(graph,root,expected-1);}catch(const std::runtime_error&){rejected=true;}
            assert(rejected);++denied;
        }
      }
    std::vector<Frame> chain(max_functions,Frame{max_nodes,max_args,{}});
    for(std::size_t i=1;i<chain.size();++i)chain[i-1].calls.push_back(i);
    const auto expected=wrapper_bytes+max_functions*frame_bytes(max_nodes)+(max_functions-1)*outgoing_bytes(max_args);
    assert(acyclic_cleanup_bound(chain,0,expected)==expected && bound(chain,0)==expected);
    bool invalid=false;chain.back().calls.push_back(chain.size());
    try{(void)acyclic_cleanup_bound(chain,0,expected);}catch(const std::invalid_argument&){invalid=true;}
    assert(invalid);
    std::printf("accepted=%u budget_denied=%u cycle_denied=%u max_chain=%zu invalid_target=1\n",accepted,denied,cycles,expected);
}
