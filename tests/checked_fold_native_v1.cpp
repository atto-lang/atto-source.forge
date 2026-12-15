#include "codegen/checked_fold_native.hpp"
#include <array>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
using namespace oresforge;
int main(int argc,char** argv){
  if(argc!=2)return 2;
  const std::string dir=argv[1];
  const auto lo=std::numeric_limits<std::int64_t>::min();
  const auto hi=std::numeric_limits<std::int64_t>::max();
  const std::array<Program,5> programs{{
    {{{Op::Parameter,0},{Op::Constant,20},{Op::Constant,22},{Op::Add,0,1,2},{Op::Add,0,0,3},{Op::Return,0,4}},1},
    {{{Op::Parameter,0},{Op::Constant,hi},{Op::Constant,1},{Op::Add,0,1,2},{Op::Return,0,0}},1},
    {{{Op::Parameter,0},{Op::Constant,lo},{Op::Constant,1},{Op::Sub,0,1,2},{Op::Return,0,0}},1},
    {{{Op::Parameter,0},{Op::Constant,6},{Op::Constant,7},{Op::Mul,0,1,2},{Op::Mul,0,0,3},{Op::Return,0,4}},1},
    {{{Op::Parameter,0},{Op::Constant,7},{Op::Constant,3},{Op::Sub,0,1,2},{Op::Sub,0,0,3},{Op::Return,0,4}},1}
  }};
  for(std::size_t i=0;i<programs.size();++i){
    auto p=programs[i];
    auto baseline=emit_runtime_asm(p,Arch::X86_64);
    auto folded=emit_folded_runtime_asm(p,Arch::X86_64);
    if(i==0&&baseline==folded)return 3;
    for(const auto& [name,body]:std::array<std::pair<std::string,std::string>,2>{{{"base",baseline},{"fold",folded}}}){
      std::ofstream out(dir+"/"+std::to_string(i)+"-"+name+".s");
      out.exceptions(std::ios::badbit|std::ios::failbit);
      out<<body;out.close();
    }
  }
  Program division{{{Op::Constant,42},{Op::Constant,1},{Op::Div,0,0,1},{Op::Return,0,2}}};
  try{(void)emit_folded_runtime_asm(division,Arch::X86_64);return 4;}
  catch(const std::runtime_error&){}
}
