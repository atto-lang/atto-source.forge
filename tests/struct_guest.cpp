// g++ -std=c++20 -I. -Iinclude compiler/{frontend,ir}.cpp codegen/native.cpp tests/struct_guest.cpp -o struct_guest
#include "compiler/frontend.hpp"
#include <iostream>
#include <iterator>
#include <stdexcept>
int main() {
  std::string input{std::istreambuf_iterator<char>(std::cin),{}};
  try {
    auto program=oresforge::parse_source(input);
    if (oresforge::parse_runtime_source(input)!=program) return 2;
    std::cout<<oresforge::emit_runtime_asm(program,oresforge::Arch::X86_64);
  } catch(const std::runtime_error& e) {
    std::cerr<<e.what()<<'\n';
    return 1;
  }
}
