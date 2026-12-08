#include "include/atto/runtime_parking_effects.hpp"
#include "measured.hpp"
#include "mutant.hpp"
#include <algorithm>
#include <iostream>
#include <string_view>
using atto::CallableParking;
using atto::ParkingEffects;
using Graph=std::vector<CallableParking>;
void require(bool v){if(!v)throw std::runtime_error("resource oracle mismatch");}
ParkingEffects facts(unsigned b){return {bool(b&1),bool(b&2),bool(b&4)};}
template<class T> unsigned bits(T x){return unsigned(x.explicit_suspend)|unsigned(x.runtime_park)*2|unsigned(x.unresolved)*4;}
std::vector<measured::CallableParking> convert(const Graph& nodes){
  std::vector<measured::CallableParking> out;
  for(auto const& n:nodes)out.push_back({{n.direct.explicit_suspend,n.direct.runtime_park,n.direct.unresolved},n.calls});
  return out;
}
unsigned oracle(const Graph& g,std::size_t root){
  std::vector<std::size_t> todo{root};std::vector<bool> seen(g.size());unsigned b=0;
  while(!todo.empty()){
    auto i=todo.back();todo.pop_back();if(seen[i])continue;seen[i]=true;
    b|=bits(g[i].direct);for(auto c:g[i].calls)if(c)todo.push_back(*c);else b|=4;
  }
  return b;
}
int main(){
  std::size_t graphs=0,rows=0,scans=0,max_scans=0,max_visits=0;
  auto verify=[&](const Graph& g){
    const auto a=atto::infer_parking(g);const auto [m,v,s]=measured::infer_parking(convert(g));
    require(a.size()==g.size()&&m.size()==g.size()&&v.size()==g.size());
    std::vector<std::size_t> incoming(g.size());
    for(auto const& n:g)for(auto j:n.calls)if(j)++incoming[*j];
    std::size_t predicted=0,resolved=0;
    for(std::size_t i=0;i<g.size();++i){
      auto e=oracle(g,i);require(bits(a[i])==e&&bits(m[i])==e);
      require(v[i]>=1&&v[i]<=4);predicted+=incoming[i]*v[i];resolved+=incoming[i];max_visits=std::max(max_visits,v[i]);
    }
    require(s==predicted&&s<=4*resolved);
    ++graphs;rows+=g.size();scans+=s;max_scans=std::max(max_scans,s);
  };
  verify({});
  for(unsigned graph=0;graph<512;++graph){
    Graph g(3);
    for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j)if(graph&(1u<<(3*i+j)))g[i].calls.push_back(j);
    for(unsigned seed=0;seed<512;++seed){
      for(unsigned i=0;i<3;++i)g[i].direct=facts((seed>>(3*i))&7u);
      verify(g);
    }
    for(unsigned mask=0;mask<8;++mask){
      auto u=g;for(unsigned i=0;i<3;++i){u[i].direct={};if(mask&(1u<<i))u[i].calls.push_back(std::nullopt);}
      verify(u);
    }
  }
  for(std::size_t shape=0;shape<3;++shape){
    Graph g(1024);
    for(std::size_t i=0;i<1024;++i){
      g[i].direct=facts(i%257==0?1u<<(i%3):0u);
      for(std::size_t j=0;j<16;++j){
        if(shape==2&&j==15&&i%7==0)g[i].calls.push_back(std::nullopt);
        else g[i].calls.push_back(shape==0?(i+1)%1024:shape==1?1023:(i+j*67+1)%1024);
      }
    }verify(g);
  }
  bool caught=false;
  try{(void)mutant::infer_parking({{{false,false,false},{0}}});}
  catch(const std::runtime_error& e){if(std::string_view(e.what())!="scan bound exceeded")throw;caught=true;}
  require(caught&&graphs==266244&&rows==801792&&max_visits==4&&max_scans>16384);
  std::cout<<"FORGE_PARKING_RESOURCE_PASS graphs="<<graphs<<" rows="<<rows<<" scans="<<scans<<" max_scans="<<max_scans<<" max_visits="<<max_visits<<" mutations=1\n";
}
