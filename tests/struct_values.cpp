#include "compiler/frontend.hpp"
#include <stdexcept>
#include <string>
#include <string_view>
using namespace oresforge;

namespace {
void check(const std::string& source, std::int64_t expected) {
  auto ir=parse_source(source);
  if (parse_runtime_source(source)!=ir || interpret(ir)!=expected)
    throw std::runtime_error("struct result mismatch: "+source);
}
void deny(const std::string& source,std::string_view code) {
  for (auto parse:{parse_source,parse_runtime_source}) {
    try { (void)parse(source); }
    catch (const std::runtime_error& e) {
      if (std::string_view(e.what()).starts_with(code)) continue;
      throw;
    }
    throw std::runtime_error("unexpected admission: "+source);
  }
}
}

int main() {
  const std::string abcd=R"(
    define struct Abcd {
      int foo
      bool bar
    } with {
      constructor(int foo){ self.foo=5; self.bar=true }
    }
    fnc main():int {const Abcd x=Abcd::make)";
  check(abcd+"(17);return x.foo;}",5);
  check(abcd+"{17,false};return x.foo;}",17);
  deny(abcd+"{};return x.foo;}","E_ARITY:");
  deny(abcd+"(false);return x.foo;}","E_TYPE:");
  deny(abcd+"{17,true} with {foo:2};return x.foo;}","WITH_BACKEND_UNSUPPORTED:");
  const std::string main=" fnc main():int{const A a=A::make{};return 42;}";
  const std::string empty="define struct A {}";
  check(empty+main,42);
  deny(empty+" with {constructor(){}}"+main+" trailing","E_SYNTAX:");
  deny(empty+" with {constructor(int x){}constructor(int64 y){}}"+main,"E_DUPLICATE:");
  deny(empty+" with {mtd get():int{return false;}}"+main,"E_TYPE:");
  deny("define struct A {int n;} with {constructor(bool x){if(x){self.n=2;}else{}}}"+main,
       "E_STRUCT_INIT:");
  deny("define constructor on B(){} "+empty+main,"E_TYPE:");
  deny(empty+" fnc main():int{const A a=A::make();return 42;}","E_TYPE:");
  deny(empty+" fnc main():int{return "+std::string(70,'(')+"42"+std::string(70,')')+";}",
       "E_SOURCE_LIMIT:");
  const std::string overloaded=R"(
    define struct A as int n; end
    define constructor on A with (int x){ self.n=x+1; }
    define constructor on A(bool x){ if(x){self.n=41;}else{self.n=1;} }
    define mtd on A plus(int x):int{return self.n+x;}
    define mtd on A plus(bool x):int{return self.n;}
    fnc main():int {const A a=A::make)";
  check(overloaded+"(true);return a.plus(1);}",42);
  check(overloaded+"(6);return a.plus(true);}",7);
  // Even a discarded construction must execute checked arithmetic.
  auto ir=parse_source(overloaded+"(9223372036854775807);return 0;}");
  try { (void)interpret(ir); }
  catch(const std::runtime_error& e) {
    if (std::string_view(e.what()).find("overflow")!=std::string_view::npos) return 0;
    throw;
  }
  return 1;
}
