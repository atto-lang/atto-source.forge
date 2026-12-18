#include "compiler/sequence_native.hpp"
#include <iostream>
#include <iterator>
int main(){try{std::string s{std::istreambuf_iterator<char>(std::cin),{}}; std::cout<<oresforge::sequence_native::Parser::compile(s,oresforge::Arch::X86_64);return 0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
