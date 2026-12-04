#pragma once
#include <cstdint>
#include <span>

namespace atto::theatre {
// Candidate portable routing projection; no authority or identity comparison.
// The input is immutable for the call. Failure leaves output unchanged.
inline bool shard_index_v1(std::span<const std::uint8_t> digest,
                           std::uint32_t shard_count,
                           std::uint32_t& output) noexcept {
    if (digest.size() != 32 || shard_count == 0 || shard_count > 2147483647U) return false;
    std::uint64_t residue = 0;
    for (const auto octet : digest) residue = (residue * 256U + octet) % shard_count;
    output = static_cast<std::uint32_t>(residue);
    return true;
}
} // namespace atto::theatre
