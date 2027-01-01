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
static Node& call(Module& m){auto& n=m.functions.at(m.entry).nodes;auto it=std::find_if(n.begin(),n.end(),[](const Node& x){return !x.trailing_immediates.empty();});require(it!=n.end(),"missing compact call");return *it;}
static void reject(const Module& m){try{verify(m);}catch(const std::runtime_error&){return;}throw std::runtime_error("invalid immediate actual admitted");}
int main(int argc,char** argv){
 require(argc==2,"output directory");
 std::string dir=argv[1];
 const std::vector<std::string> cases={
 "fnc f(int x,int y):int{return x*10+y;} fnc main():int{return f(4,2);}",
 "fnc f(int a,int b,int c,int d,int e,int f):int{return a+b+c+d+e+f;} fnc main():int{return f(1,2,3,4,5,6);}",
 "fnc f(int x,int y):int{return x+y;} fnc main():int{return f(Integer.div_trunc(1,0),2);}",
 "fnc f(int x,int y):int{return x+y;} fnc main():int{return f(9223372036854775807,1);}",
 "fnc f(int x,int y):int{return x+y;} fnc main():int{const a=20; return f(a+20,2);}",
 "fnc f(int x,int y):bool{return x==y;} fnc main():int{if f(1,1) then return 42; fi return 0;}",
 "fnc f(int x,int y):int{return x*10+y;} fnc main():int{return f(y:2,x:4);}",
 "fnc f(int x,int y):int{return x+y;} fnc main():int{return f(f(1,2),4);}"
 };
 unsigned reduced=0;
 std::ofstream expected(dir+"/expected.txt");
 for(std::size_t i=0;i<cases.size();++i){
  auto a=parse(cases[i]),b=parse_compact_scalar_chains(cases[i]);
  auto x=interpret_effect(a,{}),y=interpret_effect(b,{});
  require(x.value==y.value&&x.tag==y.tag&&x.effect==y.effect,"immediate correspondence");
  require(count(b)<=count(a),"node growth");
  if(i==6)require(count(b)==count(a),"named call must retain old representation");
  else require(count(b)<count(a),"no literal reduction");
  reduced+=count(b)<count(a);
  std::ofstream(dir+"/case-"+std::to_string(i)+".s")<<emit_asm(b,Arch::X86_64);
  expected<<i<<" "<<x.value<<" "<<x.tag<<" "<<static_cast<std::uint64_t>(x.effect)<<"\n";
 }
 auto m=parse_compact_scalar_chains(cases[0]);
 require(call(m).trailing_immediates==std::vector<std::int64_t>{4,2},"literal order");
 auto bad=m;call(bad).trailing_immediates.push_back(9);reject(bad);
 bad=m;call(bad).trailing_immediates.resize(9);reject(bad);
 bad=m;call(bad).actual_labels={"x","y"};reject(bad);
 bad=m;call(bad).formal_sources={1,0};reject(bad);
 bad=m;bad.functions.front().boolean_parameters={true,false};reject(bad);
 bad=m;bad.functions.front().nodes.front().trailing_immediates={1};reject(bad);
 std::cout<<"COMPACT_CALL_HOST_PASS cases="<<cases.size()<<" reduced="<<reduced<<" controls=6\n";
}
