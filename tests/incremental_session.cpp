#include "compiler/frontend.hpp"
#include <stdexcept>
#include <fstream>
#include <iostream>
static void require(bool ok){if(!ok)throw std::runtime_error("incremental check failed");}
int main(int argc,char**argv){using namespace oresforge; if(argc!=3&&argc!=5)return 2;
 IncrementalSession s;const std::string source="fnc main(x: int): int { return x+1; }",edit="fnc main(x: int): int { return x+2; }";
 auto a=s.build(source,Arch::X86_64,true);require(!a.reused);require(a.assembly==emit_runtime_asm(parse_runtime_source(source),Arch::X86_64));
 auto b=s.build(source,Arch::X86_64);require(b.reused&&b.assembly==a.assembly);std::ofstream(argv[1])<<b.assembly;
 auto c=s.build(edit,Arch::X86_64);require(!c.reused&&c.assembly==emit_runtime_asm(parse_runtime_source(edit),Arch::X86_64));std::ofstream(argv[2])<<c.assembly;
 bool rejected=false;try{(void)s.build("fnc main(x: int): int { return missing; }",Arch::X86_64);}catch(const std::runtime_error&){rejected=true;}require(rejected);require(s.build(edit,Arch::X86_64).reused);
 const auto parses=s.frontend_runs();require(parses==3);
 auto arm=s.build(edit,Arch::ARM64);require(!arm.reused&&arm.assembly!=c.assembly);require(arm.assembly==emit_runtime_asm(parse_runtime_source(edit),Arch::ARM64));require(s.frontend_runs()==parses);
 auto warmArm=s.build(edit,Arch::ARM64);require(warmArm.reused&&warmArm.assembly==arm.assembly);
 if(argc==5){
   std::ofstream edited(argv[4]);edited<<warmArm.assembly;require(bool(edited));
   IncrementalSession other;
   auto initialX86=other.build(source,Arch::X86_64);require(!initialX86.reused);
   auto initialArm=other.build(source,Arch::ARM64);require(!initialArm.reused&&other.frontend_runs()==1);
   auto warmInitialArm=other.build(source,Arch::ARM64);require(warmInitialArm.reused);
   require(warmInitialArm.assembly==emit_runtime_asm(parse_runtime_source(source),Arch::ARM64));
   std::ofstream initial(argv[3]);initial<<warmInitialArm.assembly;require(bool(initial));
 }
 auto back=s.build(edit,Arch::X86_64);require(!back.reused&&back.assembly==c.assembly&&s.frontend_runs()==parses);
 require(s.build(edit,Arch::X86_64,true).assembly==c.assembly&&s.frontend_runs()==parses+1);
 std::cout<<"INCREMENTAL_FORGE|exact-runtime-asm|arch-fenced|rollback|cross-arch-frontend-reuse\n";}
