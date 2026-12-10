#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace oresforge::constructor_rank {
// Compiler planning only. Owner/signature identity, terminal initialization
// and private frame lowering must be established separately.
inline constexpr std::size_t max_constructors = 64;
enum class Error { none, size, edge, cycle, rank };
using Edge = std::optional<std::size_t>;
struct Certificate {
    std::array<std::uint8_t, max_constructors> ranks{};
    std::size_t count = 0;
};
inline Error validate(std::span<const Edge> edges,
                      std::span<const std::uint8_t> ranks) {
    const auto n = edges.size();
    if (n == 0 || n > max_constructors || ranks.size() != n) return Error::size;
    for (std::size_t i = 0; i < n; ++i) {
        if (ranks[i] >= n) return Error::rank;
        if (!edges[i]) {
            if (ranks[i] != 0) return Error::rank;
        } else {
            const auto j = *edges[i];
            if (j >= n) return Error::edge;
            if (static_cast<unsigned>(ranks[i]) != static_cast<unsigned>(ranks[j]) + 1u)
                return Error::rank;
        }
    }
    return Error::none;
}
// Output is assigned only after full validation. Failed construction cannot
// publish a partially initialized certificate.
inline Error certify(std::span<const Edge> edges, Certificate& out) {
    const auto n = edges.size();
    if (n == 0 || n > max_constructors) return Error::size;
    for (const auto e : edges) if (e && *e >= n) return Error::edge;
    Certificate candidate{};
    candidate.count = n;
    for (std::size_t start = 0; start < n; ++start) {
        auto current = start;
        std::size_t distance = 0;
        while (edges[current]) {
            if (++distance >= n) return Error::cycle;
            current = *edges[current];
        }
        candidate.ranks[start] = static_cast<std::uint8_t>(distance);
    }
    const auto result = validate(edges, std::span(candidate.ranks).first(n));
    if (result == Error::none) out = candidate;
    return result;
}
}
