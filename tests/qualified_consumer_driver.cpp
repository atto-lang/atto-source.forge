#include "compiler/call_native.hpp"
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
int main(int argc,char** argv){
 try{
  if(argc<2||argc>9)throw std::runtime_error("expected 1..8 explicit bindings");
  std::vector<std::string> bindings(argv+1,argv+argc);
  std::string source;char c;
  while(std::cin.get(c)){if(source.size()==4096)throw std::runtime_error("source budget");source.push_back(c);}
  std::cout<<oresforge::calls::emit_qualified_consumer_asm(source,bindings,oresforge::Arch::X86_64);
  return std::cout?0:1;
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
