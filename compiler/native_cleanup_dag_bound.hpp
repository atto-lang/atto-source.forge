#pragma once
#include "native_stack_envelope.hpp"
#include <array>
#include <limits>

namespace oresforge::calls::stack_envelope {
// Opt-in host analysis of a closed scalar call graph, using the existing ABI
// geometry. Not a cleanup lowerer: caller must separately prove effects and
// graph completeness, account for excluded host work, and reserve capacity.
inline std::size_t acyclic_cleanup_bound(const std::vector<Frame>& graph,
                                         std::size_t entry, std::size_t budget) {
    if (graph.empty() || graph.size() > max_functions || entry >= graph.size())
        throw std::invalid_argument("cleanup graph budget");
    for (const auto& f : graph) {
        (void)frame_bytes(f.nodes);
        (void)outgoing_bytes(f.args);
        if (f.calls.size() > f.nodes) throw std::invalid_argument("cleanup call inventory");
        for (auto child : f.calls)
            if (child >= graph.size()) throw std::invalid_argument("cleanup target");
    }
    std::array<unsigned char, max_functions> color{};
    std::array<std::size_t, max_functions> costs{};
    const auto add = [budget](std::size_t a, std::size_t b) {
        if (a > budget || b > budget - a) throw std::runtime_error("cleanup stack budget");
        return a + b;
    };
    const auto visit = [&](auto&& self, std::size_t i) -> std::size_t {
        if (color[i] == 1) throw std::invalid_argument("recursive cleanup graph");
        if (color[i] == 2) return costs[i];
        color[i] = 1;
        std::size_t nested = 0;
        for (auto child : graph[i].calls)
            nested = std::max(nested, add(outgoing_bytes(graph[child].args), self(self, child)));
        costs[i] = add(frame_bytes(graph[i].nodes), nested);
        color[i] = 2;
        return costs[i];
    };
    return add(wrapper_bytes, visit(visit, entry));
}
}
