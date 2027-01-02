#pragma once

#include <cstddef>
#include <cstdint>

namespace oresforge::dense {
struct Frame {
    std::int32_t status;
    std::uint8_t* memory;
    std::int64_t used;
    std::int64_t limit;
};
static_assert(offsetof(Frame,status)==0);
using Entry = std::int64_t (*)(Frame*) noexcept;

// Storage belongs to the caller. Result must be disjoint. No data survive
// as references after the call. On failure only scratch may have changed.
int run(Entry entry, std::uint8_t* memory, std::int64_t budget, std::int64_t* result) noexcept;
}
