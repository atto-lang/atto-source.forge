#include "compiler/actor_source.hpp"
#include "compiler/source_input.hpp"
#include <iostream>

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    try {
        const auto source = read_regular_source(argv[1], oresforge::actor_source::supervised_source_limit, "E_SOURCE_LIMIT");
        std::cout << oresforge::actor_source::emit_supervised_cxx(source);
        std::cout.flush();
        return std::cout ? 0 : 2;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
