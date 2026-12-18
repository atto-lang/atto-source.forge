#pragma once
#include "include/atto/runtime_parking_effects.hpp"
#include <algorithm>
#include <array>
#include <iostream>

// Shared JS/Wasm census: all directed four-node graphs, all seed masks per
// independent effect bit, and reversed edge order. Not all mixed-bit assignments.
inline void verify_four_node_parking() {
  using namespace atto;
  const auto mask=[](unsigned b){return ParkingEffects{bool(b&1),bool(b&2),bool(b&4)};};
  const auto require=[](bool ok){if(!ok) throw std::runtime_error("four-node parking closure mismatch");};
  std::size_t checked=0, reversed_checked=0, one_hop_counterexamples=0;
  for(unsigned topology=0;topology<65536;++topology) {
    std::array<unsigned,4> reach{};
    std::vector<CallableParking> nodes(4);
    for(unsigned i=0;i<4;++i) {
      reach[i]=((topology>>(4*i))&15u)|(1u<<i);
      for(unsigned j=0;j<4;++j)
        if(topology&(1u<<(4*i+j))) nodes[i].calls.push_back(j);
    }
    for(unsigned k=0;k<4;++k) for(unsigned i=0;i<4;++i)
      if(reach[i]&(1u<<k)) reach[i]|=reach[k];
    auto reversed=nodes;
    for(auto& node:reversed) std::reverse(node.calls.begin(),node.calls.end());
    for(unsigned seed=0;seed<16;++seed) {
      const std::array<unsigned,3> masks={seed,(seed+5)&15u,(seed+11)&15u};
      for(unsigned i=0;i<4;++i) {
        unsigned bits=0;
        for(unsigned b=0;b<3;++b) bits|=((masks[b]>>i)&1u)<<b;
        nodes[i].direct=reversed[i].direct=mask(bits);
      }
      const auto actual=infer_parking(nodes), reverse_actual=infer_parking(reversed);
      require(actual.size()==4 && reverse_actual.size()==4);
      for(unsigned i=0;i<4;++i) {
        unsigned expected=0, one_hop=0;
        const unsigned direct_reach=((topology>>(4*i))&15u)|(1u<<i);
        for(unsigned b=0;b<3;++b) {
          expected|=unsigned((masks[b]&reach[i])!=0)<<b;
          one_hop|=unsigned((masks[b]&direct_reach)!=0)<<b;
        }
        require(actual[i]==mask(expected) && reverse_actual[i]==mask(expected));
        require(actual[i].requires_resumable_frame()==(expected!=0));
        require(actual[i].requires_suspend_annotation()==bool(expected&1));
        require(actual[i].safe_with_exclusive_loan()==(expected==0));
        one_hop_counterexamples+=one_hop!=expected;
        ++checked;
        ++reversed_checked;
      }
    }
  }
  require(checked==4194304 && reversed_checked==checked && one_hop_counterexamples==802816);
  std::cout<<"PASS: four-node parking rows="<<checked<<", reversed="<<reversed_checked
           <<", one-hop counterexamples="<<one_hop_counterexamples<<'\n';
}
