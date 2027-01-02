#include "compiler/call_native.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
using namespace oresforge;
using namespace oresforge::calls;
namespace {
void require(bool ok,std::string_view why) {
  if(!ok)throw std::runtime_error(std::string(why));
}
const Function& entry(const Module& m){return m.functions.at(static_cast<std::size_t>(m.entry));}
void check(std::string_view source,std::int64_t expected,std::size_t nodes) {
  const auto m=parse(source);
  verify(m);
  require(entry(m).nodes.size()==nodes,"unexpected compact node count");
  require(interpret(m,{})==expected,"wrong scalar value");
  require(!emit_asm(m,Arch::X86_64).empty(),"missing native assembly");
}
template<class F> void reject(F&& f) {
  try{f();}catch(const std::runtime_error&){return;}
  throw std::runtime_error("invalid expression or effect was accepted");
}
}
int main() {
  check("fnc main():int { return 0+42; }",42,1);
  check("fnc main():int { return 42+0; }",42,1);
  check("fnc main():int { const a=0+7; const b=0+a; return 0+b; }",7,5);
  check("fnc f(int a,int b):int { return a*10+b; } fnc main():int { return 0+f(b:2,a:4); }",42,3);
  check("fnc main():int { if true && (false || true) then return 42; fi return 0; }",42,4);
  const auto lazy=parse("fnc main():int { if false && (Integer.div_trunc(1,0)==0) then return 1; fi return 2; }");
  require(interpret(lazy,{})==2,"short circuit lost");
  const auto zero=parse("fnc main():int { return 0+(Integer.div_trunc(1,0)); }");
  reject([&]{(void)interpret(zero,{});});
  const auto overflow=parse("fnc main():int { return (9223372036854775807+1)+0; }");
  reject([&]{(void)interpret(overflow,{});});
  const auto bool_effect=parse("fnc main():int { if true && (Integer.div_trunc(1,0)==0) then return 1; fi return 2; }");
  reject([&]{(void)interpret(bool_effect,{});});
  reject([]{(void)parse("fnc main():int { return 0+unknown(1); }");});
  reject([]{(void)parse("fnc f(int x):int{return x;} fnc main():int {return 0+f();}");});
  reject([]{(void)parse("fnc f():bool{return true;} fnc main():int {return 0+f();}");});
  reject([]{(void)parse("fnc main():int { return 0+true; }");});
  // Raw parser work remains bounded, even if every identity could fold.
  std::string huge="fnc main():int{return 1";
  for(int i=0;i<256;i++)huge+="+0";
  huge+=";}";
  reject([&]{(void)parse(huge);});
  std::cout<<"FORGE_IDENTITY_LOWERING_PASS positives=6 effects=3 rejected=5\n";
}
