#include "atto/scalar_lexer.hpp"
#include <cstdlib>
#include <iostream>
#include <string>
using namespace atto::forge::scalar;
static void require(bool ok) { if (!ok) std::abort(); }
int main() {
  for (std::string_view src : {"unsafe {}", "unsafe fnc f()", "fnc unsafe(){}", "// inert\runsafe {}", "// inert\nunsafe {}", "// inert\r\nunsafe {}", "/* nested /* unsafe */ */ unsafe", "α unsafe"}) {
    const auto denied = tokenize(src);
    require(denied.error == LexError::unsafe_unsupported);
    require(denied.error_offset == src.rfind("unsafe"));
  }
  for (std::string_view src : {"unsafe_tools", "_unsafe", "unsafe2", "unsafeα", "/* unsafe */", "// unsafe", "\"unsafe\"", "fnc main():int{return 42;}"}) require(tokenize(src).ok());
  std::cout << "PASS unsafe token boundary: 8 denials, 8 controls\n";
}
