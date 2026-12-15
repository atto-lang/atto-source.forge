#include "compiler/frontend.hpp"
#include <stdexcept>
#include <fstream>
#include <iostream>
static void require(bool ok){if(!ok)throw std::runtime_error("incremental check failed");}
int main(int argc,char**argv){using namespace oresforge; if(argc!=3&&argc!=5)return 2;
 IncrementalSession s;const std::string source="fnc main(x: int): int { return x+1; }",edit="fnc main(x: int): int { return x+2; }";
 auto a=s.build(source,Arch::X86_64,true);require(!a.reused);require(a.assembly==emit_runtime_asm(parse_runtime_source(source),Arch::X86_64));
 auto b=s.build(source,Arch::X86_64);require(b.reused&&b.assembly==a.assembly);std::ofstream(argv[1])<<b.assembly;
 const std::string formatted="/* formatting */ fnc main(x: int): int { return x + 1; }";
 auto fmt=s.build(formatted,Arch::X86_64);require(fmt.reused&&fmt.assembly==b.assembly&&s.frontend_runs()==2);
 require(fmt.assembly==emit_runtime_asm(parse_runtime_source(formatted),Arch::X86_64));
 require(s.build(formatted,Arch::X86_64).reused&&s.frontend_runs()==2);
 auto fmtArm=s.build(formatted,Arch::ARM64);require(!fmtArm.reused&&s.frontend_runs()==2);
 require(fmtArm.assembly==emit_runtime_asm(parse_runtime_source(formatted),Arch::ARM64));
 auto c=s.build(edit,Arch::X86_64);require(!c.reused&&c.assembly==emit_runtime_asm(parse_runtime_source(edit),Arch::X86_64));std::ofstream(argv[2])<<c.assembly;
 bool rejected=false;try{(void)s.build("fnc main(x: int): int { return missing; }",Arch::X86_64);}catch(const std::runtime_error&){rejected=true;}require(rejected);require(s.build(edit,Arch::X86_64).reused);
 const auto parses=s.frontend_runs();require(parses==4);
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
 // All instruction fields and parameter arity are part of semantic identity.
 auto ir=parse_runtime_source(source),different=ir;
 ++different.parameter_count;require(ir!=different);
 different=ir;different.instructions.at(0).value^=1;require(ir!=different);
 different=ir;different.instructions.at(0).a^=1;require(ir!=different);
 different=ir;different.instructions.at(0).b^=1;require(ir!=different);
 different=ir;different.instructions.at(0).op=Op::Return;require(ir!=different);
 auto cold=s.build(formatted,Arch::X86_64,true);require(!cold.reused&&cold.assembly==b.assembly&&s.frontend_runs()==parses+2);
 const auto cost=source.size()+ir.instructions.size()*sizeof(Instruction)+b.assembly.size();
 for(auto budget : {std::size_t{0},cost-1,cost,std::size_t{4u*1024u*1024u}}){
   IncrementalSession bounded(budget);
   auto first=bounded.build(source,Arch::X86_64);
   require(!first.reused&&first.assembly==b.assembly);
   require(bounded.retained_bytes()==(budget>=cost?cost:0));
   bool bad=false;try{(void)bounded.build("fnc main(x: int): int { return missing; }",Arch::X86_64);}
   catch(const std::runtime_error&){bad=true;}
   require(bad&&bounded.retained_bytes()==(budget>=cost?cost:0));
   auto next=bounded.build(source,Arch::X86_64);
   require(next.reused==(budget>=cost)&&next.assembly==b.assembly);
   auto forced=bounded.build(source,Arch::X86_64,true);
   require(!forced.reused&&forced.assembly==b.assembly&&bounded.retained_bytes()<=budget);
   auto cross=bounded.build(source,Arch::ARM64);
   require(!cross.reused&&cross.assembly==emit_runtime_asm(parse_runtime_source(source),Arch::ARM64));
   require(bounded.retained_bytes()<=budget);
 }
 bool excessive=false;try{IncrementalSession too_large(4u*1024u*1024u+1);}
 catch(const std::invalid_argument&){excessive=true;}require(excessive);
 std::cout<<"FORGE_SESSION_BUDGET_PASS lanes=4\\n";
 std::cout<<"INCREMENTAL_FORGE|semantic-runtime-asm|arch-fenced|rollback|format-hit|cross-arch-frontend-reuse\n";}
