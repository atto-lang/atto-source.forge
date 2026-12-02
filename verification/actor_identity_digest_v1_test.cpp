#include "runtime/actor_identity_digest_v1.hpp"
#include <openssl/evp.h>
#include <unicode/unorm2.h>
#include <unicode/ustring.h>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>
using namespace atto::theatre;
static void check(bool v) { if (!v) std::abort(); }
static bool nfc(OaidBytes b) noexcept {
    UChar text[256]; int32_t size=0; UErrorCode status=U_ZERO_ERROR;
    u_strFromUTF8(text,256,&size,reinterpret_cast<const char*>(b.data()),static_cast<int32_t>(b.size()),&status);
    if (U_FAILURE(status)) return false;
    auto* n=unorm2_getNFCInstance(&status);
    if (U_FAILURE(status)) return false;
    const bool ok=unorm2_isNormalized(n,text,size,&status);
    return U_SUCCESS(status)&&ok;
}
static bool sha(OaidBytes b,OaidDigest& out) noexcept {
    unsigned n=0;
    return EVP_Digest(b.data(),b.size(),out.data(),&n,EVP_sha256(),nullptr)==1 && n==out.size();
}
static bool failed(OaidBytes,OaidDigest& out) noexcept { out.fill(0); return false; }
static std::vector<std::uint8_t> unhex(const std::string& s) {
    auto digit=[](char c){return c<='9'?c-'0':c-'a'+10;};
    std::vector<std::uint8_t> b;
    check(s.size()%2==0);
    for(std::size_t i=0;i<s.size();i+=2) b.push_back(static_cast<std::uint8_t>(digit(s[i])*16+digit(s[i+1])));
    return b;
}
static std::string hex(OaidBytes b) {
    std::string s; constexpr char alphabet[]="0123456789abcdef";
    for(auto v:b){s+=alphabet[v>>4U];s+=alphabet[v&15U];} return s;
}
int main() {
    std::string wire,expected;
    std::size_t count=0,rejected=0;
    while(std::cin>>wire>>expected) {
        auto b=unhex(wire); OaidDigest out{};
        check(digest_oaid_v1(b,out,nfc,sha)); check(hex(out)==expected); ++count;
        auto before=out;
        check(!digest_oaid_v1(b,out,nfc,failed)&&out==before); ++rejected;
        check(!digest_oaid_v1(b,out,nfc,nullptr)&&out==before); ++rejected;
        check(!digest_oaid_v1(b,out,nullptr,sha)&&out==before); ++rejected;
        b.push_back(0);
        check(!digest_oaid_v1(b,out,nfc,sha)&&out==before); ++rejected;
    }
    check(std::cin.eof() && count==10011);
    std::cout<<count<<" digest vectors; "<<rejected<<" unchanged-output rejections\n";
}
