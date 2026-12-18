#include "runtime/actor_identity_v1.hpp"
#include <unicode/unorm2.h>
#include <unicode/ustring.h>
#include <array>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>
using namespace atto::theatre;
using Bytes = std::vector<std::uint8_t>;
static void check(bool v) { if (!v) std::abort(); }
static bool nfc(OaidBytes b) noexcept {
    UChar text[256]; int32_t size = 0; UErrorCode status = U_ZERO_ERROR;
    u_strFromUTF8(text, 256, &size, reinterpret_cast<const char*>(b.data()), static_cast<int32_t>(b.size()), &status);
    if (U_FAILURE(status)) return false;
    const auto* normalizer = unorm2_getNFCInstance(&status);
    if (U_FAILURE(status)) return false;
    const bool ok = unorm2_isNormalized(normalizer, text, size, &status);
    return U_SUCCESS(status) && ok;
}
static Bytes hex(std::string_view h) {
    auto nib = [](char c) { return c <= '9' ? c-'0' : c-'a'+10; };
    Bytes b;
    for (std::size_t i = 0; i < h.size(); i+=2) b.push_back(static_cast<std::uint8_t>(16*nib(h[i])+nib(h[i+1])));
    return b;
}
int main() {
    const std::string prefix = "4f41494401000874656e616e742d610008636f6d6d65726365000d73686f7070696e675f63617274";
    const std::array<std::string_view,10> suffixes = {"01000b637573746f6d65722d3432", "0100023432", "03000000000000002a", "04000000000000002a", "03ffffffffffffffff", "048000000000000000", "02018f123456787abc8def0123456789ab", "0503010002c3a903000000000000002a04ffffffffffffffff", "010004efbbbf78", "010004f09f9880"};
    unsigned rejects = 0;
    for (auto suffix : suffixes) {
        auto b = hex(prefix + std::string(suffix));
        check(validate_oaid_v1(b,nfc));
        check(!validate_oaid_v1(b,nullptr)); ++rejects;
        for (std::size_t n=0; n<b.size(); ++n) { check(!validate_oaid_v1(OaidBytes(b).first(n),nfc)); ++rejects; }
        b.push_back(0); check(!validate_oaid_v1(b,nfc)); ++rejects;
    }
    for (auto s : {"010001ff", "01000365cc81", "010003eda080", "010002c080", "010004f4908080", "01000100", "0100017f", "050101000161", "05020502030000000000000000030000000000000000030000000000000000", "ff"}) {
        check(!validate_oaid_v1(hex(prefix+s),nfc)); ++rejects;
    }
    Bytes max = hex("4f41494401");
    auto field = [&](std::size_t n) { max.push_back(static_cast<std::uint8_t>(n>>8)); max.push_back(static_cast<std::uint8_t>(n)); max.insert(max.end(),n,'a'); };
    field(128); field(128); field(128); max.push_back(5); max.push_back(3);
    for (auto n : {256U,256U,106U}) { max.push_back(1); field(n); }
    check(max.size()==1024 && validate_oaid_v1(max,nfc));
    max.push_back(0); check(!validate_oaid_v1(max,nfc)); ++rejects;
    std::cout << "Forge OAID: 10 golden byte inputs, exact 1024 boundary, " << rejects << " rejections\n";
}
