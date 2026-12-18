#pragma once
#include <cstdint>
#include <climits>
#include <stdexcept>
namespace oresforge::runtime::durable {
struct CompactionProgressV1 { std::uint64_t through=0; unsigned commands=0,effects=0; };
// A persistent cursor is independent of the settled producer floor.
// Retrying the exact completed boundary is a no-op. Never leap over
// unsettled work or advance by more than 32 operations in one transaction.
inline bool compaction_fits_v1(std::uint64_t accepted,std::uint64_t settled,
    std::uint64_t compacted,std::uint64_t expected,std::uint64_t through){
  return accepted<=INT64_MAX&&settled<=accepted&&compacted<=settled&&
    expected<=through&&through<=settled&&
    (through==compacted||(expected==compacted&&through>compacted&&through-compacted<=32));
}
} // namespace oresforge::runtime::durable
