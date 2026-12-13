// Exhaustive metadata encoder census; not parser or source-to-native qualification.
#include "compiler/incremental_declaration_id.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
using oresforge::decl_identity_v1::encode;
using std::string_view;

void require(bool ok) {
    if (!ok) throw std::runtime_error("Unicode declaration identity mismatch");
}

// Independent UTF-8 construction, including deliberately invalid surrogates.
std::string reference(std::uint32_t cp) {
    std::string out;
    auto byte = [&](std::uint32_t b) { out.push_back(static_cast<char>(b)); };
    auto cont = [&](std::uint32_t b) { byte(0x80u + b % 64u); };
    if (cp < 0x80u) {
        byte(cp);
    } else if (cp < 0x800u) {
        byte(0xc0u + cp / 64u); cont(cp);
    } else if (cp < 0x10000u) {
        byte(0xe0u + cp / 4096u); cont(cp / 64u); cont(cp);
    } else {
        byte(0xf0u + cp / 262144u); cont(cp / 4096u); cont(cp / 64u); cont(cp);
    }
    return out;
}

std::string encode_name(string_view name) {
    return encode("workspace:shop", "namespace", "net.http", {}, "function", name, {});
}

void reject(string_view name) {
    try {
        (void)encode_name(name);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid Unicode scalar admitted");
}
}

int main() {
    const auto baseline = encode_name("send");
    require(baseline.size() >= 12u);
    const auto prefix = baseline.size() - 12u;
    std::size_t accepted = 0, controls = 0, surrogates = 0;
    std::array<std::size_t, 4> widths{};
    for (std::uint32_t cp = 0; cp <= 0x10ffffu; ++cp) {
        const auto name = reference(cp);
        if (cp < 32u || cp == 127u) {
            reject(name); ++controls; continue;
        }
        if (cp >= 0xd800u && cp <= 0xdfffu) {
            reject(name); ++surrogates; continue;
        }
        const auto actual = encode_name(name);
        const auto n = name.size();
        require(n >= 1u && n <= 4u);
        require(actual.size() == prefix + 8u + n);
        require(actual.compare(0, prefix, baseline, 0, prefix) == 0);
        const char len[4] = {0, 0, 0, static_cast<char>(n)};
        require(actual.compare(prefix, 4u, len, 4u) == 0);
        require(actual.compare(prefix + 4u, n, name) == 0);
        require(actual.compare(prefix + 4u + n, 4u, "\0\0\0\0", 4u) == 0);
        ++widths[n - 1u];
        ++accepted;
    }
    require(accepted == 1112031u && controls == 33u && surrogates == 2048u);
    require(widths == std::array<std::size_t, 4>{95u, 1920u, 61440u, 1048576u});
    std::cout << "DECL_ID_UNICODE accepted=" << accepted
              << " controls=" << controls << " invalid_scalars=" << surrogates
              << " widths=[" << widths[0] << ", " << widths[1] << ", "
              << widths[2] << ", " << widths[3] << "]\n";
}
