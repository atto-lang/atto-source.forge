// Explicit trusted host test driver, not a package resolver.
#include "compiler/call_native.hpp"
#include <iostream>
#include <stdexcept>
#include <string>
int main(int argc,char** argv) {
  try {
    if(argc!=5)throw std::runtime_error("expected package version namespace declaration");
    std::string source;
    char c;
    while(std::cin.get(c)){
      if(source.size()==4096)throw std::runtime_error("source budget");
      source.push_back(c);
    }
    std::cout<<oresforge::calls::emit_qualified_provider_asm(source,argv[1],argv[2],argv[3],argv[4],oresforge::Arch::X86_64);
    return std::cout?0:1;
  }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
