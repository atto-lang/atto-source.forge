// Isolated compiler candidate, not installed forge_scalar routing.
#include "atto/list_pattern_guest.hpp"
#include <fstream>
#include <iostream>
#include <string>
int main(int argc,char** argv){
  if(argc!=2)return 2;
  std::ifstream in(argv[1],std::ios::binary);
  if(!in)return 2;
  std::string source(atto::forge::list_guest::max_source+1,'\0');
  in.read(source.data(),static_cast<std::streamsize>(source.size()));
  if(in.bad()||(!in.eof()&&in.fail()))return 2;
  source.resize(static_cast<std::size_t>(in.gcount()));
  const auto compiled=atto::forge::list_guest::compile(source);
  if(!compiled.ok()){
    std::cerr<<atto::forge::list_guest::error_name(compiled.error)<<"\n";
    return 2;
  }
  std::cout<<compiled.source;
  return std::cout?0:2;
}
