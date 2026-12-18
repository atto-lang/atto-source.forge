#pragma once
#include <cstdint>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace immutable_local_model {
// All ordered full binary tree shapes through six internal nodes.
inline std::vector<std::string> shapes(int internal) {
    if (internal == 0) return {"L"};
    std::vector<std::string> out;
    for (int left = 0; left < internal; ++left)
        for (const auto& a : shapes(left))
            for (const auto& b : shapes(internal - 1 - left))
                out.push_back("N" + a + b);
    return out;
}
struct Vertex { int left = -1, right = -1; bool bind = false; };
inline int build(const std::string& shape, std::size_t& pos, unsigned mask,
                 unsigned& bit, std::vector<Vertex>& tree) {
    if (shape.at(pos++) == 'L') {
        tree.push_back({});
    } else {
        const int left = build(shape, pos, mask, bit, tree);
        const int right = build(shape, pos, mask, bit, tree);
        tree.push_back({left, right, (mask & (1u << bit++)) != 0});
    }
    return static_cast<int>(tree.size()) - 1;
}
// Independent oracle: scope is inherited downwards, not recovered via parents.
inline void scopes(const std::vector<Vertex>& tree, int id, unsigned active,
                   std::vector<unsigned>& expected) {
    const auto& v = tree.at(id);
    if (v.left < 0) { expected.at(id) = active; return; }
    scopes(tree, v.left, active, expected);
    if (v.bind) active |= 1u << v.left;
    scopes(tree, v.right, active, expected);
}
struct Counts { std::uint64_t trees=0, cases=0, allowed=0, denied=0, weak=0; };
template<class Verify> Counts run(Verify verify) {
    Counts c;
    for (int n=0; n<=6; ++n) for (const auto& shape : shapes(n))
        for (unsigned mask=0; mask<(1u<<n); ++mask) {
            std::vector<Vertex> tree;
            std::size_t pos=0;
            unsigned bit=0;
            const int root=build(shape,pos,mask,bit,tree);
            if (pos!=shape.size() || bit!=static_cast<unsigned>(n))
                throw std::runtime_error("tree inventory mismatch");
            std::vector<unsigned> expected(tree.size());
            scopes(tree,root,0,expected);
            ++c.trees;
            for (int read=0; read<=root; ++read) if (tree.at(read).left<0)
                for (int ref=-1; ref<=root+1; ++ref) {
                    const bool want=ref>=0 && ref<read && (expected.at(read)&(1u<<ref));
                    if (verify(tree,read,ref)!=want)
                        throw std::runtime_error("immutable-local oracle disagreement");
                    ++c.cases;
                    if (want) ++c.allowed; else ++c.denied;
                    if ((ref>=0 && ref<read)!=want) ++c.weak;
                }
        }
    if(c.trees!=10067 || c.cases!=1005823 || c.allowed!=57771 ||
       c.denied!=948052 || c.weak!=226835)
        throw std::runtime_error("immutable-local cardinality mismatch");
    std::cout<<"FORGE_IMMUTABLE_LOCAL_MODEL trees="<<c.trees<<" cases="<<c.cases
             <<" allowed="<<c.allowed<<" denied="<<c.denied<<" weak="<<c.weak<<'\n';
    return c;
}
}
