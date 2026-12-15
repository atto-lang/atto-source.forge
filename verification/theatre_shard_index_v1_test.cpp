#include "../runtime/theatre_shard_index_v1.hpp"
#include <array>
#include <cstdlib>
#include <iostream>
#include <random>
#include <string_view>

using atto::theatre::shard_index_v1;
using Digest = std::array<std::uint8_t,32>;
static void require(bool ok) { if (!ok) std::abort(); }
static Digest parse(std::string_view hex) {
    require(hex.size() == 64);
    Digest out{};
    auto nibble = [](char c) -> unsigned {
        if (c >= '0' && c <= '9') return static_cast<unsigned>(c-'0');
        require(c >= 'a' && c <= 'f');
        return static_cast<unsigned>(c-'a'+10);
    };
    for (std::size_t i=0;i<out.size();++i)
        out[i]=static_cast<std::uint8_t>(nibble(hex[2*i])*16+nibble(hex[2*i+1]));
    return out;
}
// Independent base-2 reduction: one subtraction per bit, no modulo operator.
static std::uint32_t bit_oracle(const Digest& d,std::uint32_t n) {
    std::uint64_t r=0;
    for (auto b:d) for(int bit=7;bit>=0;--bit) {
        r=2*r+((b>>bit)&1U);
        if(r>=n) r-=n;
    }
    return static_cast<std::uint32_t>(r);
}
int main() {
    constexpr std::uint32_t counts[] = {1,2,3,7,255,256,257,1024,65535,65536,1073741825,2147483647};
    struct Vector { std::string_view hex; std::array<std::uint32_t,12> expected; };
    constexpr Vector vectors[] = {
        {"b2dbb6759eda51e096106dd0a0c9b87b29ba03d9df9008650152674bdd5f3498",{0,0,2,3,152,152,10,152,18257,13464,571978862,523057409}},
        {"1a4e6991224f7939e602c91c0113550acedf6bb441a1209171cf3a7343da458e",{0,0,2,0,14,142,32,398,63254,17806,70550189,832185774}},
        {"3588df01b187f32728f05d87036dc448ff243fd17b5c9594637c67e25fd5c964",{0,0,0,3,51,100,156,356,19431,51556,845018986,146222671}},
        {"5db6a92294e8f188daaae2f0b055b893036d70071bdc6ffdb15fcde8e55bfbe5",{0,1,1,6,187,229,149,997,5032,64485,289724607,1128379147}},
        {"ebb534b26c900b0bddb9f4df0b25588c91eb622eeb0159ec44818a9bf03e6699",{0,1,1,0,121,153,31,665,11596,26265,75460101,483604157}},
        {"d1183e38e75d7e80bc9bc06f5f4eda88cfafbcdec52ff6da2838557428da6ef2",{0,0,0,3,174,242,155,754,35364,28402,389856624,2003652645}},
        {"ea414da43c09a49b26b08175733defaed92f14260d5f8c01bdf231a63716b890",{0,0,2,0,29,144,10,144,35219,47248,206376774,1592856705}},
        {"5c74527f74cd1c57bab1edffb2f93657f65592f313a44fda02ccf96fe275e927",{0,1,1,5,67,39,54,295,34492,59687,717658202,1552887426}},
        {"fb9960999dcf996d1bba02d7a397f2daf5c27ec7e40a6fcda2c41ffe4124b8b2",{0,0,2,5,62,178,164,178,52592,47282,393504227,910221273}},
        {"a21ee2e9d7b9b1326c344ced8c71f16f88adacd8aefcefdc4b2a97b27ff409b4",{0,0,0,1,99,180,88,436,34269,2484,449085134,1664144930}},
        {"0000000000000000000000000000000000000000000000000000000000000000",{0,0,0,0,0,0,0,0,0,0,0,0}},
        {"ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff",{0,1,0,1,0,255,0,1023,0,65535,65535,255}},
        {"8000000000000000000000000000000000000000000000000000000000000000",{0,0,2,1,128,0,129,0,32768,0,32768,128}}
    };
    std::uint32_t actual=0;
    for (const auto& v:vectors) {
        const auto d=parse(v.hex);
        for(std::size_t i=0;i<std::size(counts);++i) {
            require(shard_index_v1(d,counts[i],actual));
            require(actual==v.expected[i] && actual==bit_oracle(d,counts[i]));
        }
    }
    std::mt19937 gen(0x4154544fU);
    for(unsigned i=0;i<100000;++i) {
        Digest d{};
        for(auto& b:d) b=static_cast<std::uint8_t>(gen()&255U);
        const auto n=static_cast<std::uint32_t>(gen()%2147483647U+1U);
        require(shard_index_v1(d,n,actual) && actual==bit_oracle(d,n));
    }
    const Digest d{};
    const std::array<std::uint8_t,33> oversized{};
    actual=123;
    require(!shard_index_v1(d,0,actual) && actual==123);
    require(!shard_index_v1(d,2147483648U,actual) && actual==123);
    require(!shard_index_v1(d,4294967295U,actual) && actual==123);
    require(!shard_index_v1(std::span<const std::uint8_t>(d).first(31),1,actual) && actual==123);
    require(!shard_index_v1(oversized,1,actual) && actual==123);
    require(!shard_index_v1({},1,actual) && actual==123);
    std::cout << "SHARD_INDEX_REFERENCE_PASS goldens=156 generated=100000 rejects=6\n";
}
