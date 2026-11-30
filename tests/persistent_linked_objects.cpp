#include "compiler/call_native.hpp"
#include <filesystem>
#include <array>
#include <algorithm>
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
#include "compiler/persistent_assembly.hpp"
#include <openssl/evp.h>
#include <sys/stat.h>
#include <sys/file.h>
#include <fcntl.h>
using namespace oresforge::cache;
const std::string A="fnc f(x:int):int{return x+39;} fnc g():int{return f(1)+1;} fnc main():int{return g()+1;}";
const std::string B="fnc main():int{return g()+1;} fnc g():int{return f(1)+1;} fnc f(x:int):int{return x+39;}";
const std::string SCOPE="workspace:forge-linked";
Secret hash_bytes(std::span<const std::uint8_t> data){
 Secret out{};unsigned n=0;require(EVP_Digest(data.data(),data.size(),out.data(),&n,EVP_sha256(),nullptr)==1&&n==32,"sha");return out;
}
std::string hex_digest(const Secret& d){std::string h;for(auto v:d){h+="0123456789abcdef"[v>>4];h+="0123456789abcdef"[v&15];}return h;}
std::string digest(std::string_view v){return hex_digest(hash_bytes(std::span(reinterpret_cast<const std::uint8_t*>(v.data()),v.size())));}
Bytes read_bytes(const fs::path& p){std::ifstream f(p,std::ios::binary);require(bool(f),"read");return {std::istreambuf_iterator<char>(f),std::istreambuf_iterator<char>()};}
std::uint64_t inode(const fs::path& p){struct stat s{};require(stat(p.c_str(),&s)==0,"stat");return s.st_ino;}
template<class F>void denies(F f){try{f();}catch(const std::runtime_error&){return;}throw std::logic_error("negative accepted");}
int main(int argc,char** argv){
 Secret master{};master.fill(7);const auto record=ledger_record(SCOPE,1,master);const auto pin=hash_bytes(record);
 const std::string compiler(64,'a'),toolchain(64,'b');
 const auto key=encode(Input{"linked-native-object-generation-v1",SCOPE,"source-unit","main.atto",compiler,toolchain,
  digest("linux-x86_64"),digest("closed-linked-native-call-objects-v1"),digest("generation-by-exact-assembly-partition-v1"),digest("checked-local-calls"),std::nullopt,{}});
 std::size_t calls=0;bool fail=false;
 LinkedAssembler assembler=[&](std::string_view part){++calls;if(fail)throw std::runtime_error("assembler failed");return assemble(part);};
 auto build=[&](const fs::path& root,std::string_view source,bool cold=false){return compile_cached_linked_objects(root,source,SCOPE,"main.atto",compiler,toolchain,record,pin,master,assembler,cold);};
 if(argc==2){
  auto r=build(argv[1],B);require(r.compiled==0&&r.reused==4&&r.retained&&calls==0,"restart");guest(r,42);
  std::cout<<"FORGE_PERSISTENT_CHILD=4/4\n";return 0;
 }
 require(argc==1,"args");
 Temp t;auto a=build(t.root,A);require(a.compiled==4&&a.retained&&calls==4,"initial");guest(a,42);
 auto slot=t.root/("slot-"+key.substr(0,1));auto old=read_bytes(slot);auto ino=inode(slot);
 require(execute({fs::canonical("/proc/self/exe").string(),t.root.string()})==0,"child");
 require(read_bytes(slot)==old&&inode(slot)==ino,"no-op bytes inode");
 auto edit=B;edit.replace(edit.find("x+39"),4,"x+40");
 auto b=build(t.root,edit);require(b.compiled==1&&b.reused==3&&b.retained,"edit");guest(b,43);
 auto current=read_bytes(slot);denies([&]{build(t.root,"fnc main():int{return missing();}");});
 require(read_bytes(slot)==current,"invalid rollback");
 fail=true;denies([&]{build(t.root,A,true);});fail=false;require(read_bytes(slot)==current,"assembler rollback");
 int lock=open(t.root.c_str(),O_RDONLY|O_DIRECTORY|O_CLOEXEC);require(lock>=0&&flock(lock,LOCK_EX|LOCK_NB)==0,"lock");
 denies([&]{build(t.root,edit);});close(lock);require(read_bytes(slot)==current,"contention rollback");
 denies([&]{compile_cached_linked_objects(t.root,edit,SCOPE,"main.atto",compiler,toolchain,record,Secret{},master,assembler);});
 auto warm=build(t.root,edit);require(warm.reused==4&&warm.objects==b.objects,"warm");
 auto cold=build(t.root,edit,true);require(cold.compiled==4&&cold.objects==b.objects,"cold bytes");
 auto corrupt=read_bytes(slot);corrupt.back()^=1;object(slot,corrupt);denies([&]{build(t.root,edit);});
 require(read_bytes(slot)==corrupt,"corrupt preserved");
 require(build(t.root,edit,true).compiled==4,"cold repair");
 auto good=read_bytes(slot);auto secret=ledger_admit(SCOPE,record,pin,master);auto payload=verify(key,good,secret);
 // Malformed payload signed by the test-only trusted fixture; decoder, not
 // envelope authentication, must reject truncation and trailing bytes.
 for(auto bad:std::vector<Bytes>{Bytes(payload.begin(),payload.end()-1),payload}){
  if(bad.size()==payload.size())bad.push_back(0);
  auto sealed=seal(key,bad,secret);object(slot,sealed);
  denies([&]{build(t.root,edit);});require(read_bytes(slot)==sealed,"malformed preserved");
 }
 require(build(t.root,edit,true).compiled==4,"repair again");
 // All eight stack argument slots and named-actual permutations remain
 // covered by linked_object_session; here qualify disk generation scope.
 auto preserved=read_bytes(slot);auto preserved_inode=inode(slot);
 std::size_t large_calls=0;
 LinkedAssembler oversized=[&](std::string_view){++large_calls;return Bytes(1024u*1024u,0);};
 auto uncached=compile_cached_linked_objects(t.root,edit,SCOPE,"main.atto",compiler,toolchain,record,pin,master,oversized,true);
 // Budget-only fixture: deliberately opaque bytes are never linked/executed.
 require(uncached.compiled==4&&large_calls==4&&!uncached.retained,"over-budget generation");
 require(read_bytes(slot)==preserved&&inode(slot)==preserved_inode,"over-budget rollback");
 require(build(t.root,edit).reused==4,"post-budget recovery");

 auto changed=compile_cached_linked_objects(t.root,edit,SCOPE,"main.atto",compiler,std::string(64,'c'),record,pin,master,assembler);
 require(changed.compiled==4&&changed.reused==0,"toolchain fence");guest(changed,43);
 std::cout<<"FORGE_PERSISTENT_LINKED|restart=4/4|edit=1/3|guest=42/43|rollback=pass\n";
}
