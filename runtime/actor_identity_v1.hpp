#pragma once
#include <cstddef>
#include <cstdint>
#include <span>

namespace atto::theatre {
// Strict OAID v1 framing. NFC provider must implement canonical Unicode NFC
// and must not retain the borrowed view. No authority is conferred by success.
using OaidBytes = std::span<const std::uint8_t>;
using OaidNfc = bool (*)(OaidBytes) noexcept;

inline bool oaid_utf8(OaidBytes s) noexcept {
    std::size_t i = 0;
    while (i < s.size()) {
        const auto first = s[i++];
        if (first < 0x80) {
            if (first < 0x20 || first == 0x7f) return false;
            continue;
        }
        unsigned n = 0;
        std::uint32_t value = 0, minimum = 0;
        if (first >= 0xc2 && first <= 0xdf) { n = 1; value = first & 0x1fU; minimum = 0x80; }
        else if (first >= 0xe0 && first <= 0xef) { n = 2; value = first & 0x0fU; minimum = 0x800; }
        else if (first >= 0xf0 && first <= 0xf4) { n = 3; value = first & 0x07U; minimum = 0x10000; }
        else return false;
        if (n > s.size() - i) return false;
        for (unsigned j = 0; j < n; ++j) {
            const auto c = s[i++];
            if ((c & 0xc0U) != 0x80U) return false;
            value = (value << 6U) | (c & 0x3fU);
        }
        if (value < minimum || value > 0x10ffffU || (value >= 0xd800U && value <= 0xdfffU)) return false;
    }
    return true;
}

inline bool validate_oaid_v1(OaidBytes bytes, OaidNfc nfc) noexcept {
    if (!nfc || bytes.size() < 5 || bytes.size() > 1024) return false;
    constexpr std::uint8_t magic[] = {0x4f, 0x41, 0x49, 0x44, 1};
    for (std::size_t i = 0; i < 5; ++i) if (bytes[i] != magic[i]) return false;
    std::size_t pos = 5;
    auto skip = [&](std::size_t n) noexcept {
        if (n > bytes.size() - pos) return false;
        pos += n; return true;
    };
    auto field = [&](std::size_t max) noexcept {
        if (!skip(2)) return false;
        const auto n = (static_cast<std::size_t>(bytes[pos-2]) << 8U) | bytes[pos-1];
        if (!n || n > max || n > bytes.size() - pos) return false;
        const auto s = bytes.subspan(pos, n);
        if (!oaid_utf8(s) || !nfc(s)) return false;
        return skip(n);
    };
    auto atomic = [&](std::uint8_t tag) noexcept {
        switch (tag) {
        case 1: return field(256);
        case 2: return skip(16);
        case 3: case 4: return skip(8);
        default: return false;
        }
    };
    if (!field(128) || !field(128) || !field(128) || !skip(1)) return false;
    const auto tag = bytes[pos-1];
    if (tag == 5) {
        if (!skip(1)) return false;
        const auto count = bytes[pos-1];
        if (count < 2 || count > 8) return false;
        for (unsigned i = 0; i < count; ++i) {
            if (!skip(1) || !atomic(bytes[pos-1])) return false;
        }
    } else if (!atomic(tag)) return false;
    return pos == bytes.size();
}
} // namespace atto::theatre
