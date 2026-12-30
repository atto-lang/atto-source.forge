#include "atto/scalar_emit.hpp"
#include "atto/scalar_eval.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

int main() {
  using namespace atto::forge::scalar;
  const std::string source{std::istreambuf_iterator<char>(std::cin), {}};
  const auto tree = parse_source(source);
  if (!tree.ok()) {
    std::cerr << "parser error " << static_cast<int>(tree.error) << '\n';
    std::cout << "reject\n";
    return 0;
  }
  const auto result = evaluate(tree);
  if (result.ok()) std::cout << *result.value << '\n';
  else if (result.error == EvalError::overflow) std::cout << "checked_overflow\n";
  else return 2;
  const auto cpp = emit_cpp(tree);
  if (!cpp) return 3;
  std::ofstream out("guest.cpp");
  out << *cpp;
  return out.flush() ? 0 : 4;
}
