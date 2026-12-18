#include "runtime/actor_identity_encode_v1.hpp"
#include <unicode/unorm2.h>
#include <unicode/ustring.h>
#include <array>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>
#include <limits>
using namespace atto::theatre;
static void check(bool v) { if (!v) std::abort(); }
static OaidBytes b(std::string_view s) { return {reinterpret_cast<const std::uint8_t*>(s.data()),s.size()}; }
static bool nfc(OaidBytes bytes) noexcept {
    UChar text[256]; int32_t size=0; UErrorCode status=U_ZERO_ERROR;
    u_strFromUTF8(text,256,&size,reinterpret_cast<const char*>(bytes.data()),static_cast<int32_t>(bytes.size()),&status);
    if (U_FAILURE(status)) return false;
    auto* normalizer=unorm2_getNFCInstance(&status);
    if (U_FAILURE(status)) return false;
    bool ok=unorm2_isNormalized(normalizer,text,size,&status);
    return U_SUCCESS(status)&&ok;
}
static std::string hex(OaidBytes bytes) {
    std::string result; constexpr char alphabet[]="0123456789abcdef";
    for(auto v:bytes) { result+=alphabet[v>>4U]; result+=alphabet[v&15U]; }
    return result;
}
static OaidIdentity id(OaidKey key) { return {b("tenant-a"),b("commerce"),b("shopping_cart"),key}; }
int main() {
    std::array<std::uint8_t,1024> out{};
    const std::string prefix="4f41494401000874656e616e742d610008636f6d6d65726365000d73686f7070696e675f63617274";
    unsigned golden=0, negative=0;
    auto test=[&](OaidKey k,std::string_view suffix) {
        auto n=encode_oaid_v1(id(k),out,nfc);
        check(n && hex(OaidBytes(out).first(n))==prefix+std::string(suffix));
        check(validate_oaid_v1(OaidBytes(out).first(n),nfc)); ++golden;
        for(std::size_t cap=0;cap<n;++cap) {
            out.fill(0xa5); auto before=out;
            check(!encode_oaid_v1(id(k),std::span(out).first(cap),nfc));
            check(out==before); ++negative;
        }
    };
    test(OaidAtom{OaidText{b("customer-42")}},"01000b637573746f6d65722d3432");
    test(OaidAtom{OaidText{b("42")}},"0100023432");
    test(OaidAtom{OaidUnsigned{42}},"03000000000000002a");
    test(OaidAtom{OaidSigned{42}},"04000000000000002a");
    test(OaidAtom{OaidUnsigned{UINT64_MAX}},"03ffffffffffffffff");
    test(OaidAtom{OaidSigned{INT64_MIN}},"048000000000000000");
    test(OaidAtom{OaidUuid{{0x01,0x8f,0x12,0x34,0x56,0x78,0x7a,0xbc,0x8d,0xef,0x01,0x23,0x45,0x67,0x89,0xab}}},"02018f123456787abc8def0123456789ab");
    std::array<OaidAtom,3> compound={OaidText{b("\xc3\xa9")},OaidUnsigned{42},OaidSigned{-1}};
    test(OaidCompound{compound},"0503010002c3a903000000000000002a04ffffffffffffffff");
    test(OaidAtom{OaidText{b("\xef\xbb\xbf" "x")}},"010004efbbbf78");
    test(OaidAtom{OaidText{b("\xf0\x9f\x98\x80")}},"010004f09f9880");
    auto reject=[&](OaidIdentity x,OaidNfc provider=nfc) {
        out.fill(0xa5); auto before=out;
        check(!encode_oaid_v1(x,out,provider)); check(out==before); ++negative;
    };
    for(auto s:{"", "e\xcc\x81", "\xed\xa0\x80", "\xc0\x80", "\x7f"}) reject(id(OaidAtom{OaidText{b(s)}}));
    reject(id(OaidAtom{OaidText{b("x")}}),nullptr);
    reject(id(OaidCompound{std::span(compound).first(1)}));
    std::string names(128,'a'), longkey(256,'b'), tail(106,'c'), excess(107,'c');
    std::array<OaidAtom,3> full={OaidText{b(longkey)},OaidText{b(longkey)},OaidText{b(tail)}};
    OaidIdentity max{b(names),b(names),b(names),OaidCompound{full}};
    check(encode_oaid_v1(max,out,nfc)==1024 && validate_oaid_v1(out,nfc));
    full[2]=OaidText{b(excess)}; reject(max);
    for(std::uint64_t j=0;j<10000;++j) {
        auto v=j*UINT64_C(0x9e3779b97f4a7c15);
        auto n=encode_oaid_v1(id(OaidAtom{OaidUnsigned{v}}),out,nfc);
        check(n && validate_oaid_v1(OaidBytes(out).first(n),nfc));
        std::uint64_t back=0; for(auto byte:OaidBytes(out).subspan(n-8,8)) back=(back<<8U)|byte;
        check(back==v);
    }
    // Input text can alias the destination: staging must preserve its original bytes.
    out.fill(0); out[0]='x'; out[1]='y';
    auto n=encode_oaid_v1(id(OaidAtom{OaidText{OaidBytes(out).first(2)}}),out,nfc);
    check(n && hex(OaidBytes(out).first(n))==prefix+"0100027879");
    std::cout<<golden<<" golden encodings, 10000 scalar cases, "<<negative<<" unchanged-output rejections, exact bound and alias checks\n";
}
