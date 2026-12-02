#pragma once
#include "actor_identity_v1.hpp"
#include <algorithm>
#include <array>
#include <span>

namespace atto::theatre {
using OaidDigest = std::array<std::uint8_t,32>;
// Provider computes SHA-256 over the supplied immutable bytes, without retaining
// the view. False indicates failure; it may have modified its scratch result.
using OaidSha256 = bool (*)(OaidBytes, OaidDigest&) noexcept;

// Sequential all-or-nothing output contract, not concurrent publication.
// Validate canonical bytes before hashing. Providers and inputs are trusted/stable.
// No allocation in this wrapper; provider allocation behavior is independent.
inline bool digest_oaid_v1(OaidBytes bytes, OaidDigest& output,
                           OaidNfc nfc, OaidSha256 sha256) noexcept {
    if (!sha256 || !validate_oaid_v1(bytes,nfc)) return false;
    constexpr std::uint8_t domain[] = {
        'O','R','E','S','L','A','N','G','_','A','C','T','O','R','_','I','D','_','V','1',0
    };
    std::array<std::uint8_t,sizeof(domain)+1024> frame{};
    std::copy(std::begin(domain),std::end(domain),frame.begin());
    std::copy(bytes.begin(),bytes.end(),frame.begin()+sizeof(domain));
    OaidDigest scratch{};
    if (!sha256(OaidBytes(frame).first(sizeof(domain)+bytes.size()),scratch)) return false;
    output=scratch;
    return true;
}
} // namespace atto::theatre
