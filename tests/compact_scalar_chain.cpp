#include "compiler/call_native.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
#include <limits>
using namespace oresforge;
using namespace oresforge::calls;
static void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
static std::size_t count(const Module& m){std::size_t n=0;for(const auto& f:m.functions)n+=f.nodes.size();return n;}
static bool same(ScalarOutcome a,ScalarOutcome b){return a.value==b.value&&a.tag==b.tag&&a.effect==b.effect;}
static void reject(const Module& m){try{verify(m);}catch(const std::runtime_error&){return;}throw std::runtime_error("bad compact IR admitted");}
int main(int argc,char** argv){
 require(argc==2,"output directory");
 const std::string dir=argv[1];
 const std::vector<std::string> sources={
 "fnc main():int{return 1+2+3+4;}",
 "fnc main():int{return 9223372036854775807+1+(-1);}",
 "fnc main():int{return 9223372036854775807+1+(Integer.div_trunc(1,0));}",
 "fnc main():int{return 9223372036854775807+(1+(-1));}",
 "fnc main():int{if false && (Integer.div_trunc(1,0)==0) && true then return 0; fi return 42;}",
 "fnc main():int{if true && (Integer.div_trunc(1,0)==0) && false then return 0; fi return 42;}",
 "fnc f(int x):int{return x;} fnc main():int{return f(5)+f(6)+f(7)-f(4)+f(8)+f(9);}",
 "fnc main():int{const x=3; return x+x+x+x;}",
 "fnc main():int{if true && true && true then return 42; fi return 0;}",
 "fnc main():int{return 0+0+42+0+0;}",
 "fnc main():int{return 9223372036854775807+0+1+0+(Integer.div_trunc(1,0));}",
 "fnc main():int{return 0+(Integer.div_trunc(1,0))+0+42;}",
 "fnc main():int{if true && false && (Integer.div_trunc(1,0)==0) then return 0; fi return 42;}",
 "fnc main():int{if true && (Integer.div_trunc(1,0)==0) && true then return 0; fi return 42;}",
 "fnc main():int{const x=0+1+0; return x+0+41+0;}",
 "fnc main():int{if true && true && (Integer.div_trunc(1,0)==0) && false then return 0; fi return 42;}",
 "fnc main():int{if true && true && false && (Integer.div_trunc(1,0)==0) then return 0; fi return 42;}",
 "fnc main():int{if true && (9223372036854775807+1==0) && false then return 0; fi return 42;}",
 "fnc main():int{if (Integer.div_trunc(1,0)==0) && true && false then return 0; fi return 42;}",
 "fnc main():int{if true && true && true && true then return 42; fi return 0;}",
 "fnc main():int{if true && true && (false || true) && false then return 0; fi return 42;}"
 };
 std::ofstream expected(dir+"/expected.txt");
 unsigned reduced=0;
 for(std::size_t i=0;i<sources.size();++i){
  auto legacy=parse(sources[i]), compact=parse_compact_scalar_chains(sources[i]);
  auto a=interpret_effect(legacy,{}),b=interpret_effect(compact,{});
  require(same(a,b),"interpreter divergence");
  std::cerr<<"COMPACT_CHAIN_NODES case="<<i<<" legacy="<<count(legacy)<<" compact="<<count(compact)<<"\n";
  require(count(compact)<=count(legacy),"node count grew");
  if(i<15) reduced+=count(compact)<count(legacy);
  std::ofstream(dir+"/case-"+std::to_string(i)+".s")<<emit_asm(compact,Arch::X86_64);
  expected<<i<<" "<<a.value<<" "<<a.tag<<" "<<static_cast<std::uint64_t>(a.effect)<<"\n";
 }
 require(reduced>=7,"expected chain reductions");
 auto m=parse_compact_scalar_chains("fnc main():int{return 1+2+3;}");
 auto& nodes=m.functions.at(m.entry).nodes;
 require(nodes.back().kind==Kind::AddChain,"missing compact node");
 auto bad=m;bad.functions.at(bad.entry).nodes.back().children.pop_back();reject(bad);
 bad=m;bad.functions.at(bad.entry).nodes.back().children[1]=bad.functions.at(bad.entry).nodes.back().children[0];reject(bad);
 bad=m;bad.functions.at(bad.entry).nodes.back().value=1;reject(bad);
 bool actor_denied=false;
 try{(void)emit_actor_conditional_asm(m,Arch::X86_64);}catch(const std::runtime_error&){actor_denied=true;}
 require(actor_denied,"unqualified actor work metering admitted compact chain");
 std::string long_expr="fnc main():int{return 1";
 for(int i=0;i<64;++i)long_expr+="+1";
 long_expr+=";}";
 bool denied=false;try{(void)parse_compact_scalar_chains(long_expr);}catch(const std::runtime_error&){denied=true;}
 require(denied,"chain operand cap");
 std::cout<<"COMPACT_CHAIN_HOST_PASS cases="<<sources.size()<<" reduced="<<reduced<<" controls=5\n";
}
