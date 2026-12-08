#include "compiler/call_native.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
using namespace oresforge;
using namespace oresforge::calls;
int main(int argc,char** argv){
 if(argc!=4)return 2;
 std::ifstream file(argv[2],std::ios::binary);
 if(!file)return 2;
 const std::string source((std::istreambuf_iterator<char>(file)),{});
 try{
   const std::string profile=argv[1];
   if(profile!="legacy"&&profile!="compact")return 2;
   auto module=profile=="legacy"?parse(source):parse_compact_scalar_chains(source);
   verify(module);
   std::size_t total=0;
   for(const auto& fn:module.functions){
     total+=fn.nodes.size();
     std::cout<<"FUNCTION_NODES "<<fn.name<<" "<<fn.nodes.size()<<"\n";
   }
   auto result=interpret_effect(module,{});
   std::cout<<"GUEST_OUTCOME "<<result.value<<" "<<result.tag<<" "<<static_cast<std::uint64_t>(result.effect)<<" "<<total<<"\n";
   auto assembly=emit_asm(module,Arch::X86_64);
   std::ofstream out(argv[3],std::ios::binary);
   out<<assembly;
   if(!out)return 2;
   return 0;
 }catch(const std::runtime_error& e){std::cerr<<"GUEST_DENIED "<<e.what()<<"\n";return 1;}
}
