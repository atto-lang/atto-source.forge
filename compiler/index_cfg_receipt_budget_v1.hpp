#pragma once
#include <cstddef>
#include <string_view>

namespace oresforge::index_cfg_budget_v1 {
inline constexpr std::size_t limit = 1u << 20;
// A necessary transport bound for canonical logical keys. Grammar is checked
// separately. Reserve the two JSON delimiters and final receipt newline.
inline bool quoted_key_fits(std::string_view key, std::size_t cap = limit) {
    if (cap < 3 || key.size() > cap - 3) return false;
    auto remaining = cap - 3 - key.size();
    for (char byte : key) {
        if (byte == '"') {
            if (remaining == 0) return false;
            --remaining;
        }
    }
    return true;
}
} // namespace oresforge::index_cfg_budget_v1
