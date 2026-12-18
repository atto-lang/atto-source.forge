#pragma once
#include <cstddef>
#include <stdexcept>

namespace oresforge::calls::stack_budget {
// An opt-in host preflight, not a runtime reservation or a measured bound.
// The caller must supply an appropriate reserve for all excluded stack use.
enum class Status { fits, reserve_exceeds_budget, envelope_exceeds_remaining };
struct Receipt {
    std::size_t envelope_bytes, budget_bytes, reserve_bytes, remaining_bytes;
    Status status;
};
inline Receipt assess(std::size_t envelope, std::size_t budget, std::size_t reserve) {
    if (reserve > budget)
        return {envelope, budget, reserve, 0, Status::reserve_exceeds_budget};
    const auto remaining = budget - reserve;
    return {envelope, budget, reserve, remaining,
            envelope <= remaining ? Status::fits : Status::envelope_exceeds_remaining};
}
inline Receipt require_fit(std::size_t envelope, std::size_t budget, std::size_t reserve) {
    const auto receipt = assess(envelope, budget, reserve);
    if (receipt.status != Status::fits)
        throw std::runtime_error("native stack preflight exceeds supplied budget");
    return receipt;
}
}
