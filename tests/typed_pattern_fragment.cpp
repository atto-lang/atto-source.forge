#ifdef NDEBUG
#undef NDEBUG
#endif
// HOST-ONLY native pattern reference tests. No Atto guest source compiled.
#include "atto/typed_pattern_fragment.hpp"
#include <cassert>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>
#include <iostream>

using atto::forge::pattern::Type;
using atto::forge::pattern::Kind;
using atto::forge::pattern::Error;
using atto::forge::pattern::compile;
using atto::forge::pattern::reference_match_i64;
namespace p = atto::forge::pattern;

static p::Compiled parse(std::string_view source, Type type=Type::integer) {
  return compile(source,type,std::nullopt,true,true,true);
}
static void rejection(std::string_view source, Error expected,
                      Type ty=Type::integer) {
  const auto c=parse(source,ty);
  assert(c.error==expected);
  assert(!c.ok());
}
int main() {
  const auto inferred=parse("...");
  const auto explicit_typed=compile("...",Type::integer,Type::integer,true,true,true);
  assert(inferred.ok() && explicit_typed.ok());
  assert(inferred.fragment.items.size()==1 && explicit_typed.fragment.items.size()==1);
  assert(inferred.fragment.items[0].kind==Kind::rest);
  assert(compile("...",Type::any,Type::integer,true,true,true).error==Error::type);
  assert(compile("...",Type::integer,{},false,true,true).error==Error::context);
  assert(compile("...",Type::integer,{},true,false,true).error==Error::context);
  assert(compile("...",Type::integer,{},true,true,false).error==Error::constexpr_required);

  const auto counted=parse("...(3 of int)");
  assert(counted.ok() && counted.fragment.items.size()==3);
  for(const auto& a:counted.fragment.items)assert(a.kind==Kind::is_type && a.type==Type::integer);
  const auto repeated=parse("...(3 of 7)");
  assert(repeated.ok());
  assert(reference_match_i64(repeated.fragment,{7,7,7}).matched);
  assert(!reference_match_i64(repeated.fragment,{7,8,7}).matched);
  const auto zero=parse("...(0 of int), 9");
  assert(zero.ok() && zero.fragment.items.size()==1);

  const auto left=parse("...");
  const auto right=parse("7, ...");
  const auto combined=p::compose({left.fragment,right.fragment},Type::integer);
  assert(combined.ok() && combined.fragment.items.size()==3);
  assert(p::compose({left.fragment,left.fragment},Type::integer).error==Error::source);
  assert(p::compose({left.fragment,parse("...",Type::any).fragment},Type::integer).error==Error::type);

  const auto in_list=parse("..., 3, 4, 5, ...");
  assert(in_list.ok());
  auto hit=reference_match_i64(in_list.fragment,{1,2,3,4,5,9});
  assert(hit.error==Error::none && hit.matched);
  assert(hit.rest_regions.size()==2);
  assert((hit.rest_regions[0]==std::pair<std::size_t,std::size_t>(0,2)));
  assert((hit.rest_regions[1]==std::pair<std::size_t,std::size_t>(5,6)));
  assert(!reference_match_i64(in_list.fragment,{1,3,4,8,5}).matched);
  const auto twice=parse("..., 3, ..., 3");
  assert(twice.ok());
  assert(!reference_match_i64(twice.fragment,{3}).matched);
  hit=reference_match_i64(twice.fragment,{3,3});
  assert(hit.matched && hit.rest_regions.size()==2);
  assert((hit.rest_regions[0]==std::pair<std::size_t,std::size_t>(0,0)));
  assert((hit.rest_regions[1]==std::pair<std::size_t,std::size_t>(1,1)));

  assert(parse("is int",Type::any).ok());
  assert(parse("is !bool",Type::integer).ok());
  rejection("is !int",Error::type);
  rejection("is int as val x",Error::binding,Type::any);
  rejection("-0",Error::source);
  rejection("is bool",Error::type);
  rejection("8",Error::type,Type::text);
  rejection("true",Error::type);
  assert(parse("\"a,b\"",Type::text).ok());
  assert(parse("\"a as b\"",Type::text).ok());
  assert(parse("\"a\\\"b\"",Type::text).ok());

  for(const auto invalid:{
    "get_secret()", "await read()", "..._", "_...",
    "...(2 of ...)", "...(2 of ...(1 of int))",
    "...(2..4 of int)", "...(n of int)", "...(3 of List.of(1))",
    "...(3 of int", "...,",
    "..., ...", "1, (2,3)", "\"bad\\z\""
  }) rejection(invalid,Error::source,Type::any);
  rejection("...(0 of is int as val x)",Error::binding);
  rejection("...(129 of int)",Error::budget);
  rejection("...(9999999999999999999999 of int)",Error::budget);
  rejection(std::string(4097,'x'),Error::budget);
  rejection(std::string("\xE2\x80\xAE")+"...",Error::source,Type::any);

  const auto oversized=reference_match_i64(parse("...").fragment,
      std::vector<std::int64_t>(257,1));
  assert(oversized.error==Error::budget && !oversized.matched);
  assert(reference_match_i64(parse("...",Type::text).fragment,{1}).error==Error::type);
  // Independent exhaustive recursive oracle, short finite domain only.
  // Enumerate every legal length <=5 pattern over wildcard/rest/0/1 and
  // every binary list length <=6. Compare exact leftmost-shortest witnesses.
  using Regions=std::vector<std::pair<std::size_t,std::size_t>>;
  auto oracle=[](auto&& self,const p::Fragment& f,const std::vector<std::int64_t>& a,
                 std::size_t i,std::size_t j,Regions& regions)->bool{
    if(i==f.items.size())return j==a.size();
    const auto& item=f.items[i];
    if(item.kind==Kind::rest){
      for(std::size_t end=j;end<=a.size();++end){
        regions.emplace_back(j,end);
        if(self(self,f,a,i+1,end,regions))return true;
        regions.pop_back();
      }
      return false;
    }
    if(j==a.size()||(item.kind==Kind::int_literal&&item.integer!=a[j]))return false;
    return self(self,f,a,i+1,j+1,regions);
  };
  std::uint64_t cases=0,patterns=0,matched=0;
  for(std::size_t len=0;len<=5;++len){
    std::size_t count=1;for(std::size_t i=0;i<len;++i)count*=4;
    for(std::size_t bits=0;bits<count;++bits){
      p::Fragment f;f.type=Type::integer;auto code=bits;bool legal=true;
      for(std::size_t i=0;i<len;++i){
        p::Atom a;const auto symbol=code%4;code/=4;
        if(symbol==0)a.kind=Kind::one;
        else if(symbol==1)a.kind=Kind::rest;
        else {a.kind=Kind::int_literal;a.integer=static_cast<std::int64_t>(symbol-2);}
        if(a.kind==Kind::rest&&!f.items.empty()&&f.items.back().kind==Kind::rest)legal=false;
        f.items.push_back(a);
      }
      if(!legal)continue;
      ++patterns;
      for(std::size_t n=0;n<=6;++n)for(std::size_t k=0;k<(std::size_t{1}<<n);++k){
        std::vector<std::int64_t> a(n);for(std::size_t j=0;j<n;++j)a[j]=(k>>j)&1u;
        Regions expected;
        const bool hit=oracle(oracle,f,a,0,0,expected);
        const auto actual=reference_match_i64(f,a);
        if(actual.error!=Error::none||actual.matched!=hit||actual.rest_regions!=expected)return 1;
        ++cases;if(hit)++matched;
      }
    }
  }
  if(cases!=patterns*127||!matched||matched==cases)return 1;
  auto forged=parse("...").fragment;forged.items.push_back(forged.items.front());
  if(reference_match_i64(forged,{1}).error!=Error::source)return 1;
  forged.items.resize(1);forged.items[0].kind=Kind::bool_literal;
  if(reference_match_i64(forged,{1}).error!=Error::type)return 1;
  std::cout<<"PATTERN_REFERENCE_PASS cases="<<cases<<" patterns="<<patterns<<" matched="<<matched<<"\n";
}
