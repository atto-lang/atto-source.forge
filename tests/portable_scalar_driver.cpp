#include "compiler/call_native.hpp"
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
int main(int argc,char** argv) {
 try{
  if(argc<2||argc>10)throw std::runtime_error("mode or binding budget");
  std::string s;char c;
  while(std::cin.get(c)){if(s.size()==4096)throw std::runtime_error("source budget");s.push_back(c);}
  auto arch=oresforge::Arch::X86_64;
  std::string mode=argv[1];
  if(mode=="provider"&&argc==6)
   std::cout<<oresforge::calls::emit_portable_provider_asm(s,argv[2],argv[3],argv[4],argv[5],arch);
  else if(mode=="consumer"&&argc>=3){
   std::vector<std::string> bindings(argv+2,argv+argc);
   std::cout<<oresforge::calls::emit_portable_consumer_asm(s,bindings,arch);
  }else throw std::runtime_error("invalid mode or arguments");
  return std::cout?0:1;
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
