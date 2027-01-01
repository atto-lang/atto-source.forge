#include "compiler/call_native.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
using namespace oresforge;
using namespace oresforge::calls;
static void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
static std::size_t count(const Module& m){std::size_t n=0;for(const auto& f:m.functions)n+=f.nodes.size();return n;}
static void reject(const Module& m){try{verify(m);}catch(const std::runtime_error&){return;}throw std::runtime_error("invalid binding sequence accepted");}
int main(int argc,char** argv){
 require(argc==2,"output directory");
 std::string dir=argv[1];
 std::vector<std::string> cases={
 "fnc main():int{const a=1; const b=a+2; const c=b+3; return a+b+c;}",
 "fnc main():int{const a=9223372036854775807+1; const b=Integer.div_trunc(1,0); return a+b;}",
 "fnc main():int{const a=1; const b=Integer.div_trunc(1,0); const c=9223372036854775807+1; return c;}",
 "fnc main():int{if true then return 42; fi const a=Integer.div_trunc(1,0); const b=a+1; return b;}",
 "fnc f(int x):int{return x+1;} fnc main():int{const a=f(1); const b=f(a); const c=f(b); return c;}",
 "fnc main():int{const a=1; const b=a+2; if b==3 then return a; fi const c=b+2; const d=c+3; return d;}"
 };
 std::ofstream expected(dir+"/expected.txt");
 unsigned reduced=0;
 for(std::size_t i=0;i<cases.size();++i){
   auto a=parse(cases[i]), b=parse_compact_scalar_chains(cases[i]);
   auto x=interpret_effect(a,{}),y=interpret_effect(b,{});
   require(x.value==y.value&&x.tag==y.tag&&x.effect==y.effect,"legacy/compact mismatch");
   require(count(b)<count(a),"binding reduction absent");
   reduced++;
   std::cout<<"BIND_SEQ_NODES case="<<i<<" legacy="<<count(a)<<" compact="<<count(b)<<"\n";
   std::ofstream(dir+"/case-"+std::to_string(i)+".s")<<emit_asm(b,Arch::X86_64);
   expected<<i<<" "<<x.value<<" "<<x.tag<<" "<<static_cast<std::uint64_t>(x.effect)<<"\n";
 }
 auto m=parse_compact_scalar_chains("fnc main():int{const a=1; const b=a+2; const c=b+3; return c;}");
 auto& f=m.functions.at(m.entry);
 require(f.nodes.at(f.result).kind==Kind::BindSeq,"missing sequence");
 auto bad=m;bad.functions.at(bad.entry).nodes.at(f.result).children.pop_back();reject(bad);
 bad=m;auto& children=bad.functions.at(bad.entry).nodes.at(f.result).children;std::swap(children[0],children[1]);reject(bad);
 bad=m;bad.functions.at(bad.entry).nodes.at(f.result).value=1;reject(bad);
 bad=m;auto& nodes=bad.functions.at(bad.entry).nodes;auto it=std::find_if(nodes.begin(),nodes.end(),[](const Node& n){return n.kind==Kind::IntLocal;});require(it!=nodes.end(),"missing local");it->value=f.nodes.at(f.result).children.back();reject(bad);
 bool actor=false;try{(void)emit_actor_conditional_asm(m,Arch::X86_64);}catch(const std::runtime_error&){actor=true;}
 require(actor,"unqualified actor emitter accepted");
 std::cout<<"BIND_SEQ_HOST_PASS cases="<<cases.size()<<" reduced="<<reduced<<" controls=5\n";
}
