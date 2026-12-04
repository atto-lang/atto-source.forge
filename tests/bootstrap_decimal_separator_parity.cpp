#include "compiler/frontend.hpp"
#include "compiler/ir.hpp"
#include "include/atto/scalar_eval.hpp"
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
using namespace oresforge;
static void require(bool ok,const char* what){if(!ok)throw std::runtime_error(what);}
static std::string source(const std::string& value){return "fnc main():int{return "+value+";}";}
int main(){
  const struct Case { const char* text; std::int64_t expected; } cases[]={
    {"1_000-900",100},{"1_2_3+4",127},{"9_223_372_036_854_775_807",INT64_MAX},
    {"-9_223_372_036_854_775_808",INT64_MIN},{"0_0_4_2",42}
  };
  for(const auto& c:cases){
    auto s=source(c.text);
    require(interpret(parse_source(s))==c.expected,"bootstrap value");
    require(interpret(parse_runtime_source(s))==c.expected,"runtime value");
    auto v=atto::forge::scalar::evaluate_source(s);
    require(v.ok()&&v.value==c.expected,"canonical scalar value");
  }
  for(const char* bad:{"1_","1__2","_1","1_+2","9_223_372_036_854_775_808","-9_223_372_036_854_775_809","1_0.5","1_0e2"}){
    auto s=source(bad);bool denied=false;
    try{(void)parse_runtime_source(s);}catch(const std::runtime_error&){denied=true;}
    require(denied,"invalid decimal admitted");
  }
}
