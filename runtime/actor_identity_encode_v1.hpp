#pragma once
#include "actor_identity_v1.hpp"
#include <array>
#include <algorithm>
#include <variant>

namespace atto::theatre {
struct OaidText { OaidBytes bytes; };
struct OaidUuid { std::array<std::uint8_t,16> bytes; };
struct OaidUnsigned { std::uint64_t value; };
struct OaidSigned { std::int64_t value; };
using OaidAtom = std::variant<OaidText,OaidUuid,OaidUnsigned,OaidSigned>;
struct OaidCompound { std::span<const OaidAtom> items; };
using OaidKey = std::variant<OaidAtom,OaidCompound>;
struct OaidIdentity {
    OaidBytes tenant, name_space, actor_type;
    OaidKey key;
};

// Trusted immutable descriptors and NFC provider. Output may alias input bytes:
// all reads and validation finish before the output copy. No writes on failure.
// Returns encoded size, or zero on failure. Scratch is bounded stack storage.
inline std::size_t encode_oaid_v1(const OaidIdentity& id,
                                  std::span<std::uint8_t> output,
                                  OaidNfc nfc) noexcept {
    if (!nfc) return 0;
    std::array<std::uint8_t,1024> scratch{};
    std::size_t pos = 0;
    auto put = [&](OaidBytes b) noexcept {
        if (b.size() > scratch.size()-pos) return false;
        std::copy(b.begin(),b.end(),scratch.begin()+static_cast<std::ptrdiff_t>(pos));
        pos += b.size(); return true;
    };
    auto byte = [&](std::uint8_t x) noexcept { return put(OaidBytes(&x,1)); };
    auto text = [&](OaidBytes b, std::size_t max) noexcept {
        if (b.empty() || b.size()>max || !oaid_utf8(b) || !nfc(b)) return false;
        return byte(static_cast<std::uint8_t>(b.size()>>8U)) &&
               byte(static_cast<std::uint8_t>(b.size()&0xffU)) && put(b);
    };
    auto integer = [&](std::uint8_t tag, std::uint64_t n) noexcept {
        if (!byte(tag)) return false;
        for (unsigned i=8; i>0; --i)
            if (!byte(static_cast<std::uint8_t>(n>>((i-1U)*8U)))) return false;
        return true;
    };
    auto atom = [&](const OaidAtom& a) noexcept {
        if (auto p=std::get_if<OaidText>(&a)) return byte(1) && text(p->bytes,256);
        if (auto p=std::get_if<OaidUuid>(&a)) return byte(2) && put(p->bytes);
        if (auto p=std::get_if<OaidUnsigned>(&a)) return integer(3,p->value);
        if (auto p=std::get_if<OaidSigned>(&a)) return integer(4,static_cast<std::uint64_t>(p->value));
        return false;
    };
    constexpr std::uint8_t magic[]={0x4f,0x41,0x49,0x44,1};
    if (!put(magic) || !text(id.tenant,128) || !text(id.name_space,128) || !text(id.actor_type,128)) return 0;
    if (auto p=std::get_if<OaidAtom>(&id.key)) {
        if (!atom(*p)) return 0;
    } else if (auto p=std::get_if<OaidCompound>(&id.key)) {
        const auto items=p->items;
        if (items.size()<2 || items.size()>8 || !byte(5) || !byte(static_cast<std::uint8_t>(items.size()))) return 0;
        for (const auto& item:items) if (!atom(item)) return 0;
    } else return 0;
    if (pos>output.size()) return 0;
    std::copy_n(scratch.begin(),pos,output.begin());
    return pos;
}
} // namespace atto::theatre
