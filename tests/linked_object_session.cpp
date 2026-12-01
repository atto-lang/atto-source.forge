#include "compiler/call_native.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <cstdlib>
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
 auto b=s.build(m+g+f);require(b.compiled==0&&b.reused==4&&b.objects==a.objects&&calls==4,"reorder");guest(b,42);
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
 std::cout<<"FORGE_LINKED_OBJECT|reorder=0/4|edit=1/3|abi=2/2|guest=42/43|overflow=65537\n";
}
