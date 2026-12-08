#include "atto/closed_recursive_stage.hpp"
#include <iostream>
#include <stdexcept>
#include <string_view>
using namespace atto::forge::recursive;
static void require(bool ok){if(!ok)throw std::logic_error("workspace regression");}
int main(int argc,char** argv){
  require(argc==2);
  const std::string_view mode=argv[1];
  const Stage identity{{{Op::arg}},0,{{std::nullopt,0}}};
  const Stage count{{{Op::arg},{Op::literal,0,0,0},{Op::literal,0,0,1},
    {Op::sub,0,2},{Op::self,3},{Op::add,4,2}},0,{{0,1},{std::nullopt,5}}};
  require(workspace_frames(identity)==2);
  require(workspace_frames(count)==5*1025);
  require(workspace_frames(Stage{})==0);
  Stage deep=identity;
  for(std::size_t i=0;i<63;++i)deep.nodes.push_back({Op::neg,i});
  deep.arms[0].body=63;
  require(workspace_frames(deep)==65);
  auto bad=deep;bad.nodes.push_back({Op::neg,63});require(workspace_frames(bad)==0);
  std::optional<std::string> source;
  if(mode=="bindings"){
    const Stage first{{{Op::literal,0,0,21}},0,{{std::nullopt,0}}};
    const Stage second{{{Op::local,0},{Op::literal,0,0,2},{Op::mul,0,1}},0,{{std::nullopt,2}}};
    const Stage use_second{{{Op::local,1}},0,{{std::nullopt,0}}};
    source=emit_pipeline(use_second,{identity},{first,second});
  }else if(mode=="deep")source=emit(deep,42);
  else{
    auto fn=emit_function(mode=="small"||mode=="empty"?identity:count,0);
    require(fn.has_value());source=preamble()+*fn;
    if(mode=="small")*source+="int main(){Frame storage[1]{};(void)evaluate0(42,storage);}\n";
    else if(mode=="empty")*source+="int main(){(void)evaluate0(42,{});}\n";
    else if(mode=="reuse")*source+=R"(int main(){static Frame a[5125]{},b[5125]{};if(evaluate0(1024,a)!=1024||evaluate0(42,b)!=42||evaluate0(7,a)!=7)return 1;std::printf("PASS\n");}
)";
    else return 2;
  }
  require(source.has_value());
  require(source->find("std::vector")==std::string::npos);
  std::cout<<*source;
}
