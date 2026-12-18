// Standalone bounded projection test: actual header, constructed ASTs.
// Compile with -std=c++20 -I. and pass the executable to index_scalar_body_oracle.py.
#include "compiler/index_declarations_v1.hpp"
#include <iostream>
using namespace oresforge::calls;
using oresforge::index_facts::body_facts;
int make(Function& f, int code, int base){
  if(code<3){ f.nodes.push_back({code==0?Kind::Constant:Kind::Parameter,code==0?1:code-1}); return static_cast<int>(f.nodes.size()-1); }
  int n=code-3, op=n/(base*base), a=(n/base)%base,b=n%base;
  int x=make(f,a,3), y=make(f,b,3);
  f.nodes.push_back({std::vector<Kind>{Kind::Add,Kind::Sub,Kind::Mul}.at(op),0,"",{x,y}});
  return static_cast<int>(f.nodes.size()-1);
}
int main(){
  Module m; Function callee; callee.name="target"; callee.parameters={"a","b"}; m.functions.push_back(callee);
  for(int a=0;a<30;++a) for(int b=0;b<30;++b){
    Function f; f.name="relay"; f.parameters={"x","y"};
    int x=make(f,a,3), y=make(f,b,3);
    f.nodes.push_back({Kind::Call,0,"target",{x,y},0}); f.result=static_cast<int>(f.nodes.size()-1);
    std::string result="sentinel";
    if(!body_facts(m,f,"relay/2",result)) return 1;
    std::cout<<"CASE "<<a<<" "<<b<<"\n"<<result;
    for(int mode=0;mode<5;++mode){
      auto bad=f;
      if(mode==0)bad.nodes.back().actual_labels={"a","b"};
      if(mode==1)bad.nodes.back().formal_sources={1,0};
      if(mode==2)bad.nodes.back().callee=-1;
      if(mode==3)bad.nodes[y].kind=Kind::Call;
      if(mode==4)bad.nodes.back().trailing_immediates={7};
      result="sentinel";
      if(body_facts(m,bad,"relay/2",result)||result!="sentinel")return 2;
    }
  }
  for(int a=0;a<30;++a){
    Function f; f.name="relay"; f.parameters={"x","y"};
    f.result=make(f,a,3);
    std::string result="sentinel";
    if(!body_facts(m,f,"relay/2",result)) return 3;
    std::cout<<"RETURN "<<a<<"\n"<<result;
    for(int mode=0;mode<3;++mode){
      auto bad=f;
      if(mode==0)bad.result=-1;
      if(mode==1)bad.returns_bool=true;
      if(mode==2)bad.nodes[static_cast<std::size_t>(bad.result)].kind=Kind::Call;
      result="sentinel";
      if(body_facts(m,bad,"relay/2",result)||result!="sentinel")return 4;
    }
  }
  std::cerr<<"900 call cases, 30 return cases, 4590 denial controls\n";
}
