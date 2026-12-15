#include "compiler/call_native.hpp"
#include <filesystem>
#include <array>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <cstdlib>
#include <thread>
#include <unistd.h>
#include <sys/wait.h>
namespace fs=std::filesystem;
using namespace oresforge::calls;
void require(bool v,const char* msg){if(!v)throw std::runtime_error(msg);}
struct Temp{
 fs::path root;
 Temp(){std::string p=(fs::temp_directory_path()/"forge-linked-XXXXXX").string();auto* r=mkdtemp(p.data());if(!r)throw std::runtime_error("mkdtemp");root=r;}
 ~Temp(){std::error_code ec;fs::remove_all(root,ec);}
};
int execute(std::vector<std::string> args){
 std::vector<char*> argv;for(auto& a:args)argv.push_back(a.data());argv.push_back(nullptr);
 auto pid=fork();require(pid>=0,"fork");
 if(pid==0){execvp(argv[0],argv.data());_exit(127);}
 int status=0;require(waitpid(pid,&status,0)==pid,"wait");require(WIFEXITED(status),"child signal");return WEXITSTATUS(status);
}
void write(const fs::path& p,std::string_view v){std::ofstream f(p,std::ios::binary);f.write(v.data(),static_cast<std::streamsize>(v.size()));require(bool(f),"write");}
void object(const fs::path& p,const std::vector<std::uint8_t>& v){write(p,std::string_view(reinterpret_cast<const char*>(v.data()),v.size()));}
std::vector<std::uint8_t> assemble(std::string_view asm_text){
 Temp t;auto a=t.root/"part.s",o=t.root/"part.o";write(a,asm_text);
 require(execute({"cc","-c",a.string(),"-o",o.string()})==0,"assemble");
 require(fs::file_size(o)<=1024*1024,"object limit");std::ifstream f(o,std::ios::binary);
 return {std::istreambuf_iterator<char>(f),std::istreambuf_iterator<char>()};
}
void guest(const ObjectGeneration& g,long expected,unsigned long effect=0){
 Temp t;auto host=t.root/"host.cpp",bin=t.root/"guest";
 write(host,"#include <cstdint>\nstruct Outcome{std::int64_t value;std::uint64_t tag,effect;};\nextern \"C\" void oresforge_entry_effect(Outcome*,std::int64_t,std::int64_t,std::int64_t,std::int64_t);\nint main(){Outcome out{-1,99,99};oresforge_entry_effect(&out,0,0,0,0);return out.value=="+std::to_string(expected)+" && out.tag==0 && out.effect=="+std::to_string(effect)+" ? 0 : 1;}\n");
 std::vector<std::string> args{"c++",host.string()};
 for(std::size_t i=0;i<g.objects.size();++i){auto p=t.root/(std::to_string(i)+".o");object(p,g.objects[i]);args.push_back(p.string());}
 args.push_back("-o");args.push_back(bin.string());require(execute(args)==0,"link");require(execute({bin.string()})==0,"guest");
}
int main(){
 std::size_t calls=0;bool fail=false;
 LinkedObjectSession s([&](std::string_view part){++calls;if(fail)throw std::runtime_error("test assembler failure");return assemble(part);});
 const std::string f="fnc f(x:int):int{return x+39;}",g="fnc g():int{return f(1)+1;}",m="fnc main():int{return g()+1;}";
 auto a=s.build(f+g+m);require(a.compiled==4&&a.reused==0&&a.retained,"cold");guest(a,42);
 std::array<std::string,3> decls{f,g,m};
 std::array<int,3> order{0,1,2};
 std::size_t permutations=0;
 do{
   auto b=s.build(decls[static_cast<std::size_t>(order[0])]+decls[static_cast<std::size_t>(order[1])]+decls[static_cast<std::size_t>(order[2])]);
   require(b.compiled==0&&b.reused==4&&b.objects==a.objects&&calls==4,"reorder");
   guest(b,42);++permutations;
 }while(std::next_permutation(order.begin(),order.end()));
 require(permutations==6,"permutations");
 auto edit="fnc f(x:int):int{return x+40;}"+g+m;
 auto c=s.build(edit);require(c.compiled==1&&c.reused==3,"edit");guest(c,43);
 auto d=s.build("fnc unused(a:int):int{return a;}"+edit);require(d.compiled==1&&d.reused==4,"insert");guest(d,43);
 auto e=s.build(edit);require(e.compiled==0&&e.reused==4,"remove");
 auto abi="fnc f(x:int,y:int):int{return x+40;} fnc g():int{return f(1,2)+1;}"+m;
 auto v=s.build(abi);require(v.compiled==2&&v.reused==2,"abi");guest(v,43);
 auto before=calls;
 try{(void)s.build("fnc main():int{return missing();}");throw std::logic_error("accepted bad source");}catch(const std::runtime_error&){}
 require(calls==before,"invalid assembled");
 fail=true;try{(void)s.build(f+g+m,true);throw std::logic_error("accepted assembler failure");}catch(const std::runtime_error&){}fail=false;
 auto warm=s.build(abi);require(warm.compiled==0&&warm.reused==4&&warm.objects==v.objects,"rollback");
 auto cold=s.build(abi,true);require(cold.compiled==4&&cold.objects==v.objects,"cold bytes");
 auto named=s.build("fnc f(a:int,b:int):int{return a*10+b;} fnc main():int{return f(b:2,a=4);}");guest(named,42);
 auto swapped=s.build("fnc f(b:int,a:int):int{return a*10+b;} fnc main():int{return f(b:2,a=4);}");
 require(swapped.compiled==2&&swapped.reused==1,"named binding");guest(swapped,42);
 auto overflow=s.build("fnc f(a:int):int{return a+1;} fnc main():int{return f(9223372036854775807);}");guest(overflow,0,65537);
 auto stack=s.build("fnc f(a:int,b:int,c:int,d:int,e:int,h:int,i:int,j:int):int{return a+b+c+d+e+h+i+j;} fnc main():int{return f(1,2,3,4,5,6,7,14);}");
 guest(stack,42);
 auto unused=s.build("fnc f(a:int,b:int,c:int,d:int,e:int,h:int,i:int,j:int):int{return a+b+c+d+e+h+i+j;} fnc main():int{return f(1,2,3,4,5,6,7,14);} fnc spare(x:int):int{return x;}");
 require(unused.compiled==1&&unused.reused==3,"stack insertion");guest(unused,42);
 // Current-main typed Boolean formal admission must survive partitioning.
 const std::string typed="fnc choose(b:bool):int{return b ? 42 : 43;} fnc main():int{return choose(true);}";
 auto typed_first=s.build(typed);guest(typed_first,42);
 auto typed_edit=s.build("fnc choose(b:bool):int{return b ? 42 : 43;} fnc main():int{return choose(false);}");
 require(typed_edit.compiled==1&&typed_edit.reused==2,"typed Boolean caller edit");guest(typed_edit,43);
 const auto typed_before=calls;
 bool invalid_bool=false;
 try{(void)s.build("fnc choose(b:bool):int{return b ? 42 : 43;} fnc main():int{return choose(1);}");}
 catch(const std::runtime_error&){invalid_bool=true;}
 require(invalid_bool&&calls==typed_before,"invalid typed argument assembled");
 auto typed_warm=s.build("fnc choose(b:bool):int{return b ? 42 : 43;} fnc main():int{return choose(false);}");
 require(typed_warm.compiled==0&&typed_warm.reused==3&&typed_warm.objects==typed_edit.objects,"typed rollback");guest(typed_warm,43);
 std::cout<<"FORGE_LINKED_TYPED_BOOL|guest=42/43|edit=1/2|invalid=preassembly|rollback=pass\n";
 LinkedObjectSession* self=nullptr;bool attempted=false;
 LinkedObjectSession nested([&](std::string_view part){
   if(!attempted){attempted=true;try{(void)self->build(f+g+m);throw std::logic_error("accepted reentry");}
   catch(const std::runtime_error& err){require(std::string_view(err.what()).find("reentrant")!=std::string_view::npos,"wrong reentry error");}}
   return assemble(part);
 });self=&nested;
 auto n=nested.build(f+g+m);require(attempted&&n.compiled==4,"reentry control");guest(n,42);
 require(nested.build(f+g+m).reused==4,"reentry recovery");
 std::cout<<"FORGE_LINKED_HARDEN|permutations=6|stack_args=8|reentry=rejected\n";
 // Checked generation commits only after the complete real guest links/runs.
 auto stable=s.build_checked(f+g+m,[&](const ObjectGeneration& candidate){guest(candidate,42);});
 require(stable.retained,"checked stable retention");
 auto reject_before=calls;
 bool link_failed=false;
 try {
   (void)s.build_checked(edit,[&](const ObjectGeneration& candidate){
     require(candidate.compiled==1&&candidate.reused==3,"candidate edit");
     // Real linker failure: deliberately omit the entry object in the candidate.
     auto incomplete=candidate; incomplete.objects.pop_back();
     guest(incomplete,43);
   });
 } catch(const std::runtime_error&){link_failed=true;}
 require(link_failed&&calls==reject_before+1,"link failure not exercised");
 auto after=s.build(f+g+m);
 require(after.compiled==0&&after.reused==4&&after.objects==stable.objects,"failed link rollback");
 bool recursive_denied=false;
 auto checked=s.build_checked(edit,[&](const ObjectGeneration& candidate){
   try{(void)s.build(f+g+m);}catch(const std::runtime_error& ex){
     recursive_denied=std::string_view(ex.what()).find("reentrant build")!=std::string_view::npos;
   }
   guest(candidate,43);
 });
 require(recursive_denied&&checked.compiled==1&&checked.reused==3,"checked edit/reentry");
 auto hit=s.build(edit);
 require(hit.compiled==0&&hit.reused==4&&hit.objects==checked.objects,"checked commit");
 std::size_t attempts=0;bool fail_second=false;
 LinkedObjectSession partial([&](std::string_view part){
   ++attempts;if(fail_second&&attempts==2)throw std::runtime_error("second assembler failed");
   return assemble(part);
 });
 auto baseline=partial.build(f+g+m);
 attempts=0;fail_second=true;bool assembly_failed=false;
 try{(void)partial.build(edit,true);}catch(const std::runtime_error&){assembly_failed=true;}
 require(assembly_failed&&attempts==2,"partial failure not exercised");
 fail_second=false;auto recovered=partial.build(f+g+m);
 require(recovered.compiled==0&&recovered.reused==4&&recovered.objects==baseline.objects,"partial assembly rollback");
 guest(recovered,42);
 std::cout<<"FORGE_CHECKED_LINK|real_link_failure_rollback=pass|partial_assembly_rollback=pass|reentry_denied=pass|guest=42/43\n";
 // Synthetic bounded assembler tests retention policy, not native code.
 bool large=false;std::size_t fake_calls=0;
 LinkedObjectSession bounded([&](std::string_view){
   ++fake_calls;return std::vector<std::uint8_t>(large?1024u*1024u:1u,42);
 });
 auto small=bounded.build(f+g+m);
 require(small.retained&&small.compiled==4,"small cache baseline");
 std::string big_source="fnc main():int{return 42;}";
 for(int i=0;i<9;++i)big_source+=" fnc extra"+std::to_string(i)+"():int{return "+std::to_string(i)+";}";
 large=true;bool validator_called=false,denied=false;
 try {
   (void)bounded.build_checked(big_source,[&](const ObjectGeneration& candidate){
     require(!candidate.retained&&candidate.compiled==11,"over-budget candidate");
     validator_called=true;throw std::runtime_error("reject oversized generation");
   },true);
 }catch(const std::runtime_error&){denied=true;}
 require(validator_called&&denied,"oversized rejection");
 large=false;auto still=bounded.build(f+g+m);
 require(still.reused==4&&still.objects==small.objects,"rejected oversized generation evicted prior");
 large=true;auto accepted=bounded.build_checked(big_source,[&](const ObjectGeneration& candidate){
   require(!candidate.retained&&candidate.objects.size()==11,"complete over-budget candidate");
 },true);
 require(!accepted.retained,"oversized accepted retention");
 large=false;auto again=bounded.build(f+g+m);
 require(again.compiled==4&&again.reused==0,"successful non-retained generation must evict");
 std::cout<<"FORGE_CHECKED_BUDGET|reject_preserves=pass|accept_evicts=pass\n";
 // A fully warm candidate still requires validation, and rejecting it must
 // not evict or change the currently published generation.
 std::size_t checked_calls=0, validations=0;
 LinkedObjectSession warm_checked([&](std::string_view part){
   ++checked_calls;return assemble(part);
 });
 auto committed=warm_checked.build(f+g+m);
 bool warm_rejected=false;
 try {
   (void)warm_checked.build_checked(f+g+m,[&](const ObjectGeneration& candidate){
     require(candidate.retained&&candidate.compiled==0&&candidate.reused==4
       &&candidate.objects==committed.objects,"warm candidate identity");
     ++validations;guest(candidate,42);
     throw std::runtime_error("deliberate warm validation refusal");
   });
 }catch(const std::runtime_error& ex){
   warm_rejected=std::string_view(ex.what())=="deliberate warm validation refusal";
 }
 require(warm_rejected&&validations==1&&checked_calls==4,"warm validator must run");
 bool absent_validator=false;
 try{(void)warm_checked.build_checked(edit,{});}
 catch(const std::invalid_argument& ex){
   absent_validator=std::string_view(ex.what())=="generation validator required";
 }
 require(absent_validator&&checked_calls==4,"empty validator must not assemble");
 auto preserved=warm_checked.build_checked(f+g+m,[&](const ObjectGeneration& candidate){
   ++validations;guest(candidate,42);
 });
 require(validations==2&&preserved.reused==4&&preserved.compiled==0
   &&preserved.objects==committed.objects&&checked_calls==4,"warm rejection rollback");
 // Invalid assembler output must fail before validation or publication.
 // These fake bytes are used only for cache-budget controls, never linked.
 std::size_t budget_calls=0, budget_validations=0;
 int bad_output=0;
 LinkedObjectSession object_budget([&](std::string_view){
   ++budget_calls;
   return std::vector<std::uint8_t>(bad_output==1?0u:bad_output==2?1024u*1024u+1u:1u,42);
 });
 auto budget_stable=object_budget.build(f+g+m);
 for(int mode:{1,2}){
   bad_output=mode;const auto before_bad=budget_calls;
   bool object_denied=false;
   try{(void)object_budget.build_checked(edit,[&](const ObjectGeneration&){++budget_validations;},true);}
   catch(const std::runtime_error& ex){
     object_denied=std::string_view(ex.what())=="E_FORGE_OBJECT: object budget";
   }
   require(object_denied&&budget_calls==before_bad+1&&budget_validations==0,"invalid object denial");
   bad_output=0;
   const auto before_hit=budget_calls;
   auto recovered_budget=object_budget.build(f+g+m);
   require(recovered_budget.compiled==0&&recovered_budget.reused==4
     &&recovered_budget.objects==budget_stable.objects&&budget_calls==before_hit,"object budget rollback");
 }
 std::cout<<"FORGE_LINKED_VALIDATION_FENCE|warm_reject=pass|empty_validator=pass|empty_object=pass|oversize_object=pass|rollback=pass\n";
 // Actual compiler consumer, with detached read-only handle and a reader
 // on a different thread during real candidate validation.
 std::shared_ptr<const LinkedObjectObservation> detached;
 {
   LinkedObjectSession observed(assemble,true);
   detached=observed.observation();
   require(detached&&detached->read(0)==BuildMetadata{}&&!detached->read(2),"initial observation");
   auto first=observed.build_checked(f+g+m,[&](const ObjectGeneration& candidate){
     guest(candidate,42);
     std::thread reader([&]{require(detached->read(1)==BuildMetadata{},"premature observation");});
     reader.join();
   });
   require(first.retained&&detached->read(0)==BuildMetadata{1,4,0,1,4},"cold observation");
   bool denied=false;
   try{(void)observed.build_checked(edit,[&](const ObjectGeneration& candidate){
     guest(candidate,43);
     require(detached->read(0)==BuildMetadata{1,4,0,1,4},"candidate leaked");
     throw std::runtime_error("observation reject");
   });}catch(const std::runtime_error& ex){denied=std::string_view(ex.what())=="observation reject";}
   require(denied&&detached->read(0)==BuildMetadata{1,4,0,1,4},"rejected observation");
   auto warm=observed.build(f+g+m);
   require(warm.reused==4&&detached->read(0)==BuildMetadata{2,0,4,1,4},"warm observation");
   auto edited=observed.build_checked(edit,[&](const ObjectGeneration& candidate){guest(candidate,43);});
   require(edited.compiled==1&&detached->read(0)==BuildMetadata{3,1,3,1,4},"edit observation");
 }
 require(detached->read(1)==BuildMetadata{3,1,3,1,4},"detached lifetime");
 require(!s.observation(),"default observation disabled");
 std::cout<<"FORGE_LINKED_OBSERVATION_PASS guest=42/43 rejected=unchanged warm=published detached=valid\n";
 std::cout<<"FORGE_LINKED_OBJECT|reorder=0/4|edit=1/3|abi=2/2|guest=42/43|overflow=65537\n";
}
