#pragma once
#include "compiler/call_native.hpp"
#include "compiler/native_stack_envelope.hpp"
#include "compiler/native_stack_budget.hpp"

namespace oresforge::calls {
// Informational host-only estimate for the current verified native-call ABI.
// Not a runtime stack reservation, not an admission decision, and not a
// total process or actor stack measurement. Always use the real depth limit.
inline std::size_t native_stack_envelope(const Module& program) {
    verify(program);
    std::vector<stack_envelope::Frame> graph;
    graph.reserve(program.functions.size());
    for (const auto& fn : program.functions) {
        stack_envelope::Frame frame{fn.nodes.size(), fn.parameters.size(), {}};
        for (const auto& node : fn.nodes) {
            if (node.kind == Kind::Call || node.kind == Kind::BoolCall ||
                node.kind == Kind::ResultCall || node.kind == Kind::OptionCall)
                frame.calls.push_back(static_cast<std::size_t>(node.callee));
        }
        graph.push_back(std::move(frame));
    }
    return stack_envelope::bound(graph, static_cast<std::size_t>(program.entry));
}
// Explicit opt-in host admission before invoking native code. No implicit
// change to existing entrypoints; caller supplies total budget and reserve.
inline stack_budget::Receipt require_native_stack_budget(
    const Module& program, std::size_t budget, std::size_t reserve) {
    return stack_budget::require_fit(native_stack_envelope(program),budget,reserve);
}
}
