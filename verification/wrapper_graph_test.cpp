#include "wrapper_graph.hpp"
#include <array>
#include <cassert>
#include <iostream>
using oresforge::calls::wrapper_graph_v1::admitted;
int main(){
    unsigned accepted=0,rejected=0;
    for(unsigned mask=0;mask<65536;++mask){
        std::vector<std::vector<std::size_t>> edges(4);
        std::array<std::array<bool,4>,4> reach{};
        for(unsigned i=0;i<4;++i)for(unsigned j=0;j<4;++j)
            if(mask&(1u<<(i*4+j))){edges[i].push_back(j);reach[i][j]=true;}
        for(unsigned k=0;k<4;++k)for(unsigned i=0;i<4;++i)for(unsigned j=0;j<4;++j)
            reach[i][j]=reach[i][j]||(reach[i][k]&&reach[k][j]);
        bool acyclic=true;
        for(unsigned i=0;i<4;++i)acyclic=acyclic&&!reach[i][i];
        assert(admitted(edges)==acyclic);
        if(acyclic)++accepted;else ++rejected;
    }
    std::vector<std::vector<std::size_t>> chain(64);
    for(unsigned i=0;i<63;++i)chain[i].push_back(i+1);
    assert(admitted(chain));
    chain[63].push_back(0);assert(!admitted(chain));
    chain[63][0]=64;assert(!admitted(chain));
    assert(!admitted({}));assert(!admitted(std::vector<std::vector<std::size_t>>(65)));
    assert(accepted==543 && rejected==64993);
    std::cout<<"WRAPPER_GRAPH_PASS accepted="<<accepted<<" rejected="<<rejected<<" boundaries=5\n";
}
