#pragma once
#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <vector>

namespace oresforge::calls::stack_envelope {
// Host-only conservative envelope, relative to RSP immediately before the
// public entry call. Excludes caller stack, OS/signal handling and host work.
// Keep these constants synchronized with call_native.cpp's private x86-64 ABI.
inline constexpr std::size_t max_nodes = 256, max_functions = 64;
inline constexpr std::size_t max_depth = 128, max_args = 16, register_args = 4;
inline constexpr std::size_t minimum_parameter_slots = 8;
inline std::size_t parameter_slots(std::size_t args) {
    if (args > max_args) throw std::invalid_argument("frame argument budget");
    return std::max(minimum_parameter_slots, args);
}
inline constexpr std::size_t wrapper_bytes = 32, denied_call_bytes = 8;
struct Frame {
    std::size_t nodes, args;
    std::vector<std::size_t> calls;
};
inline std::size_t frame_bytes(std::size_t nodes, std::size_t args = 0) {
    if (nodes == 0 || nodes > max_nodes) throw std::invalid_argument("frame node budget");
    return ((8 * (parameter_slots(args) + 1 + nodes) + 15) / 16) * 16 + 16;
}
inline std::size_t outgoing_bytes(std::size_t args) {
    if (args > max_args) throw std::invalid_argument("frame argument budget");
    return ((8 * (args > register_args ? args - register_args : 0) + 15) / 16) * 16;
}
// Depth zero represents a call which reaches the depth guard before allocating
// a frame. Include that attempted call, even though it never returns normally.
inline std::size_t bound(const std::vector<Frame>& graph, std::size_t entry,
                         std::size_t depth = max_depth) {
    if (graph.empty() || graph.size() > max_functions || entry >= graph.size() ||
        depth == 0 || depth > max_depth) throw std::invalid_argument("frame graph budget");
    for (const auto& f : graph) {
        (void)frame_bytes(f.nodes, f.args);
        (void)outgoing_bytes(f.args);
        if (f.calls.size() > f.nodes) throw std::invalid_argument("frame call inventory");
        for (auto callee : f.calls)
            if (callee >= graph.size()) throw std::invalid_argument("frame target");
    }
    std::vector<std::size_t> prior(graph.size(), denied_call_bytes), next(graph.size());
    for (std::size_t d = 0; d < depth; ++d) {
        for (std::size_t f = 0; f < graph.size(); ++f) {
            std::size_t nested = 0;
            for (auto callee : graph[f].calls)
                nested = std::max(nested, outgoing_bytes(graph[callee].args) + prior[callee]);
            next[f] = frame_bytes(graph[f].nodes, graph[f].args) + nested;
        }
        prior.swap(next);
    }
    return wrapper_bytes + prior[entry];
}
}
