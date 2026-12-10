#include "compiler/incremental_declaration_id.hpp"
#include <iostream>
#include <set>
using namespace oresforge::decl_identity_v1;
void check(bool ok){if(!ok)throw std::runtime_error("census mismatch");}
int main(){
 const std::string pa="p_"+std::string(64,'a'),pb="p_"+std::string(64,'b');
 const Seq packages={"workspace:shop",pa,pb};
 const std::vector<Seq> paths={{},{"a"},{"a","bc"},{"ab","c"}},overloads={{},{"int"},{"x","yz"},{"xy","z"}};
 const std::vector<std::pair<S,S>> scopes={{"namespace","a"},{"namespace","a.b"},{"file","a.atto"},{"file","a/b.atto"}};
 std::set<std::string> seen;
 for(auto pkg:packages)for(auto [sk,scope]:scopes)for(const auto& en:paths)
 for(S kind:{"function","method","constructor","type","field","actor","constant"})
 for(S name:{"f","ab","a:b","é","e\xcc\x81"})for(const auto& ov:overloads){
  auto b=encode(pkg,sk,scope,en,kind,name,ov);check(seen.insert(b).second);size_t n=b.size();
  char prefix[4]={static_cast<char>(n>>24),static_cast<char>(n>>16),static_cast<char>(n>>8),static_cast<char>(n)};
  std::cout.write(prefix,4);std::cout.write(b.data(),static_cast<std::streamsize>(n));
 }
 check(seen.size()==6720 && bool(std::cout));
 size_t denied=0;
 auto reject=[&](auto f){try{f();}catch(const std::invalid_argument&){++denied;return;}throw std::runtime_error("invalid identity admitted");};
 for(unsigned c=0;c<=32;++c){std::string s="a";s+=static_cast<char>(c==32?127:c);s+='b';
 reject([&]{encode(s,"namespace","a",{},"function","f",{});});
 reject([&]{encode("p","namespace",s,{},"function","f",{});});
 reject([&]{encode("p","namespace","a",{s},"function","f",{});});
 reject([&]{encode("p","namespace","a",{},s,"f",{});});
 reject([&]{encode("p","namespace","a",{},"function",s,{});});
 reject([&]{encode("p","namespace","a",{},"function","f",{s});});}
 check(denied==198);
 for(S s:{"\xc0\x80","\xed\xa0\x80","\xf4\x90\x80\x80","\x80","\xe2\x82","\xe0\x80\x80","\xf0\x80\x80\x80"})reject([&]{encode("p","namespace","a",{},"function",s,{});});
 auto run=[&](const Seq& a){return encode("workspace:shop","namespace","net.http",{},"function","send",a);};
 std::string big(4096,'x');Seq tail(15,big);tail.push_back("x");size_t n=65536-run(tail).size()+1;check(n>0&&n<4096);
 std::string exact(n,'x'),excess(n+1,'x');tail.back()=exact;check(run(tail).size()==65536);tail.back()=excess;reject([&]{run(tail);});
 check(!run(Seq(128,"x")).empty());reject([&]{run(Seq(129,"x"));});
 reject([&]{encode("p","namespace","a.",{},"function","f",{});});
 reject([&]{encode("p","namespace",".a",{},"function","f",{});});
 reject([&]{encode("p","namespace","a..b",{},"function","f",{});});
 reject([&]{encode("p","file","a//b.atto",{},"function","f",{});});
 check(denied==211);std::cerr<<"FORGE_CENSUS=6720 REJECTED="<<denied<<"\n";
}
