// Test-only binary framing, not a compiler CLI or source-file resolver.
#include "compiler/index_unit_v1.hpp"
#include <array>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    std::ifstream in(argv[1], std::ios::binary);
    if (!in) return 2;
    for (;;) {
        std::array<unsigned char, 4> h{};
        in.read(reinterpret_cast<char*>(h.data()), 4);
        if (!in) {
            if (in.eof() && !in.bad() && in.gcount() == 0) break;
            return 2;
        }
        const auto size = std::uint32_t(h[0]) | (std::uint32_t(h[1]) << 8) |
                          (std::uint32_t(h[2]) << 16) | (std::uint32_t(h[3]) << 24);
        if (size > 8192) return 2;
        std::string unit(size, '\0');
        if (!in.read(unit.data(), static_cast<std::streamsize>(size))) return 2;
        std::cout.put(oresforge::index_unit_v1::logical_unit(unit) ? '1' : '0');
        if (!std::cout) return 2;
    }
    std::cout.flush();
    return std::cout ? 0 : 2;
}
