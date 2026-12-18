#include "atto/closed_recursive_stage.hpp"
#include <iostream>
#include <stdexcept>
#include <string_view>
using namespace atto::forge::recursive;
int main(int argc,char** argv){
  if(argc!=2)return 2;
  const Stage identity{{{Op::arg}},0,{{std::nullopt,0}}};
  const Stage literal{{{Op::literal,0,0,42}},0,{{std::nullopt,0}}};
  const Stage branch{{{Op::arg},{Op::literal,0,0,1},{Op::sub,0,1},{Op::self,2},{Op::add,3,3}},0,{{0,1},{std::nullopt,4}}};
  const std::string_view mode=argv[1];
  std::optional<std::string> out;
  if(mode=="one-exact")out=emit(identity,42,5);
  else if(mode=="one-short")out=emit(identity,42,4);
  else if(mode=="pipeline-exact")out=emit_pipeline(literal,{identity,identity},{},15);
  else if(mode=="pipeline-short")out=emit_pipeline(literal,{identity,identity},{},14);
  else if(mode=="binding-short")out=emit_pipeline(literal,{identity},{literal},14);
  else if(mode=="branch-fuel")out=emit(branch,40,1000);
  else if(mode=="invalid"){
    if(emit(identity,42,0)||emit(identity,42,max_program_fuel+1)||emit_pipeline(literal,{identity},{},0))return 1;
    return 0;
  }else return 2;
  if(!out)return 1;
  std::cout<<*out;
}
