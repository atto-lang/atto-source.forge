// Candidate host-only transaction wire witness; no compiler, transport or consensus claim.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <span>
#include <vector>
#include <openssl/evp.h>
using Id=std::array<unsigned char,16>;
using Digest=std::array<unsigned char,32>;
using Bytes=std::vector<unsigned char>;
struct Part { Id id; std::uint64_t epoch; Digest intent; bool operator==(const Part&) const=default; };
struct Receipt { Digest plan; Part part; };
template<class T> void append(Bytes& out,const T& v){out.insert(out.end(),v.begin(),v.end());}
template<std::size_t N> void tag(Bytes& out,const char (&t)[N]){out.insert(out.end(),t,t+N);}
static void check(bool v){if(!v){std::cerr<<"transaction binding failure\n";std::exit(1);}}
static Digest sha(const Bytes& b){Digest d{};unsigned n=0;check(EVP_Digest(b.data(),b.size(),d.data(),&n,EVP_sha256(),nullptr)==1&&n==32);return d;}
static bool ordered(std::vector<Part>& p){
 if(p.empty()||p.size()>32)return false;
 std::sort(p.begin(),p.end(),[](auto& a,auto& b){return a.id<b.id;});
 for(std::size_t i=0;i<p.size();++i)if(p[i].id==Id{}||!p[i].epoch||(i&&p[i-1].id==p[i].id))return false;
 return true;
}
struct Plan { Digest digest; std::vector<Part> participants; };
static std::optional<Plan> make(Id domain,Id tenant,Id tx,std::vector<Part> p){
 if(domain==Id{}||tenant==Id{}||tx==Id{}||!ordered(p))return {};
 Bytes b;tag(b,"atto-tx-plan-v1");append(b,domain);append(b,tenant);append(b,tx);b.push_back(static_cast<unsigned char>(p.size()));
 for(auto& v:p){append(b,v.id);for(int i=7;i>=0;--i)b.push_back(static_cast<unsigned char>(v.epoch>>(i*8)));append(b,v.intent);}
 return Plan{sha(b),std::move(p)};
}
static std::optional<Digest> decision(const Plan& p,unsigned char outcome){
 if(outcome!=1&&outcome!=2)return {};
 Bytes b;tag(b,"atto-tx-decision-v1");append(b,p.digest);b.push_back(outcome);return sha(b);
}
static bool complete(const Plan& p,std::span<const Receipt> r){
 if(r.size()!=p.participants.size())return false;
 std::vector<Part> parts;
 for(auto& v:r){if(v.plan!=p.digest)return false;parts.push_back(v.part);}
 return ordered(parts)&&parts==p.participants;
}
template<std::size_t N> static std::array<unsigned char,N> fill(unsigned char c){std::array<unsigned char,N> a{};a.fill(c);return a;}
static std::string hex(const Digest& d){std::string s;for(auto v:d){s+="0123456789abcdef"[v>>4];s+="0123456789abcdef"[v&15];}return s;}
static std::vector<Part> parts(unsigned n){
 std::vector<Part> p;
 for(unsigned i=1;i<=n;++i)p.push_back({fill<16>(i),i==1?1:i==2?UINT64_C(9007199254740993):UINT64_MAX,fill<32>(i+10)});
 return p;
}
int main(){
 const auto d=fill<16>(1),t=fill<16>(2),x=fill<16>(3);
 auto p=make(d,t,x,parts(3));check(p.has_value());
 check(hex(p->digest)=="a9dc0d8a7463981817c6c1a8a82dd9c0f3640c02d3ab33fe6aa8c83f6534ecb2");
 check(hex(*decision(*p,1))=="6be96314ee73f01db5dab9a80ce3e01fda51d1866e7591f4a07eb530a3adfd1d");
 check(hex(*decision(*p,2))=="99ba34bb2057b86135ec71e402405495134979933f0ff6628e53b914c358fca2");
 check(!decision(*p,0)&&!decision(*p,3));
 unsigned subsets=0,permutations=0;
 for(unsigned n:{3u,5u}){
  auto ps=parts(n);auto plan=*make(d,t,x,ps);
  do{check(make(d,t,x,ps)->digest==plan.digest);++permutations;}while(std::next_permutation(ps.begin(),ps.end(),[](auto&a,auto&b){return a.id<b.id;}));
  std::vector<Receipt> rs;for(auto& a:plan.participants)rs.push_back({plan.digest,a});
  for(unsigned mask=0;mask<(1u<<n);++mask){std::vector<Receipt> sub;for(unsigned i=0;i<n;++i)if(mask&(1u<<i))sub.push_back(rs[i]);check(complete(plan,sub)==(mask==(1u<<n)-1));++subsets;}
  auto foreign=*make(d,t,fill<16>(4),parts(n));auto bad=rs;bad[0].plan=foreign.digest;check(!complete(plan,bad));
  bad=rs;bad[1]=bad[0];check(!complete(plan,bad));bad=rs;bad[1].part.epoch--;check(!complete(plan,bad));
  bad=rs;bad[1].part.intent[0]^=1;check(!complete(plan,bad));std::reverse(rs.begin(),rs.end());check(complete(plan,rs));
 }
 check(!make(d,t,x,{})&&!make(d,t,x,parts(33))&&make(d,t,x,parts(32)).has_value());
 auto bad=parts(3);bad[1].id=bad[0].id;check(!make(d,t,x,bad));bad=parts(3);bad[0].epoch=0;check(!make(d,t,x,bad));
 check(!make(Id{},t,x,parts(3))&&!make(d,Id{},x,parts(3))&&!make(d,t,Id{},parts(3)));
 check(make(fill<16>(4),t,x,parts(3))->digest!=p->digest&&make(d,fill<16>(4),x,parts(3))->digest!=p->digest);
 std::cout<<"FORGE_TX_HOST_PASS subsets="<<subsets<<" permutations="<<permutations<<" guest_atto=0\n";
 return 0;
}
