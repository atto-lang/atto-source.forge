#include "atto/scalar_parser.hpp"
#include <iostream>
#include <string>

int main() {
  using namespace atto::forge::scalar;
  auto check = [](const std::string& body, std::string_view expected) {
    const auto source = "fnc main() : int { " + body + " return 1; }";
    const auto result = parse_source(source);
    if (parse_error_name(result.error) != expected) {
      std::cerr << source << " got " << parse_error_name(result.error) << '\n';
      return false;
    }
    return result.ok() == (expected == "NONE");
  };
  for (auto token : {"throw!x;", "raise!x;", "panic!x;", "copy!!x;", "trap!?x;"})
    if (!check(token, "E_BANG_KEYWORD_WHITESPACE")) return 1;
  for (auto body : {"rt fail;", "rt /* gap */ fail;", "rt\nfail;"})
    if (!check(body, "E_REMOVED_RT_FAIL")) return 2;
  for (auto trivia : {"", "/* rt fail; throw!x; */", "// rt fail;\n"})
    if (!check(trivia, "NONE")) return 3;
  for (auto text : {"trap!? x", "copy!! x", "throw! x", "trap!=x", "trap!eq x", "thrower!x"})
    if (tokenize(text).error == LexError::bang_keyword_whitespace) return 4;
  return 0;
}
