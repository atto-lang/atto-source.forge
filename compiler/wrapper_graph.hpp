#pragma once
#include <cstddef>
#include <vector>
namespace oresforge::calls::wrapper_graph_v1 {
// Closed graph: at most 64 functions, every edge resolves, no cycles.
inline bool admitted(const std::vector<std::vector<std::size_t>>& edges) {
    if (edges.empty() || edges.size()>64) return false;
    std::vector<unsigned> state(edges.size());
    const auto visit=[&](auto&& self,std::size_t i)->bool {
        if(i>=edges.size() || state[i]==1)return false;
        if(state[i]==2)return true;
        state[i]=1;
        for(auto j:edges[i])if(!self(self,j))return false;
        state[i]=2;return true;
    };
    for(std::size_t i=0;i<edges.size();++i)if(!visit(visit,i))return false;
    return true;
}
}
