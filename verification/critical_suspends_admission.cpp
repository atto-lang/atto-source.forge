#include "compiler/frontend.hpp"
#include "compiler/call_native.hpp"
#include <stdexcept>
#include <string>
#include <string_view>
static void check(bool ok) { if (!ok) throw std::runtime_error("effect admission mismatch"); }
template<class F> static void deny(F f, std::string_view diagnostic) {
  try { f(); } catch(const std::runtime_error& e) {
    check(std::string_view(e.what()).find(diagnostic)!=std::string_view::npos); return;
  }
  throw std::runtime_error("unsupported effect admitted");
}
int main() {
  for (const std::string keyword : {"critical","suspends","susp","suspend","⧖","∂"}) {
    const std::string_view expected = keyword=="critical" ? "E_CRITICAL_UNLOWERED" : "E_SUSPENDS_UNLOWERED";
    for (const std::string source : {
        keyword+" fnc main():int{return 42;}",
        "pub "+keyword+" fnc main():int{return 42;}",
        "fnc main():int{"+keyword+" {return 42;}}",
        "fnc main():int{return 42;} // comment\r"+keyword+" {}"}) {
      deny([&]{(void)oresforge::parse_source(source);},expected);
      deny([&]{(void)oresforge::parse_runtime_source(source);},expected);
      deny([&]{(void)oresforge::calls::parse(source);},expected);
    }
  }
  for (const std::string_view source : {
      "critical /* nested /* comment */ ok */ suspends fnc main():int{return 42;}",
      "suspends // comment\n critical fnc main():int{return 42;}"}) {
    const auto d=source.starts_with("critical")?"E_CRITICAL_UNLOWERED":"E_SUSPENDS_UNLOWERED";
    deny([&]{(void)oresforge::parse_source(source);},d);
    deny([&]{(void)oresforge::calls::parse(source);},d);
  }
  for (const std::string_view source : {
      "fnc main():int{/* critical /* suspends ⧖ ∂ */ outer */ return 42;}",
      "fnc main():int{return 42;} // ⧖ ∂ susp",
      "fnc critical_helper():int{return 42;} fnc main():int{return critical_helper();}",
      "fnc suspends_helper():int{return 42;} fnc main():int{return suspends_helper();}"}) {
    (void)oresforge::parse_source(source); (void)oresforge::calls::parse(source);
  }
  deny([]{(void)oresforge::calls::parse("fnc main():int{/* unterminated");},"unterminated block comment");
  std::string deep="fnc main():int{";
  for(int n=0;n<129;++n) deep+="/*";
  deny([&]{(void)oresforge::calls::parse(deep);},"block comment nesting too deep");
}
