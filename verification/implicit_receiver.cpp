#include "compiler/call_native.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>

int main(int argc, char** argv) {
  if (argc != 2) return 2;
  std::ifstream input(argv[1]);
  if (!input) return 2;
  const std::string source(std::istreambuf_iterator<char>{input}, {});
  try {
    const auto program = oresforge::calls::parse(source);
    oresforge::calls::verify(program);
    std::cout << oresforge::calls::emit_asm(program, oresforge::Arch::X86_64);
    return 0;
  } catch (const std::runtime_error& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
