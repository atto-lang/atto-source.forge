// HOST_ONLY scalar logical-slot framing reference, not artifact admission.
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>
using Bytes=std::vector<std::uint8_t>;
using Fields=std::array<std::string,10>;
static void check(bool ok){if(!ok)throw std::runtime_error("slot invariant failed");}
static Fields fields(const std::string& m){
    return {"atto-scalar-logical-slot-v1","fixture/app",m,"atto-llvm-1",
            "llvm-aot-v1","ownership-strict-v1","i64()",m,m,"value"};
}
static bool printable(unsigned char c){return c>=32 && c<=126;}
static std::optional<Bytes> encode(const Fields& f){
    Bytes out;
    for(const auto& s:f){
        if(s.empty()||s.size()>256)return std::nullopt;
        for(unsigned char c:s)if(!printable(c))return std::nullopt;
        auto n=static_cast<std::uint32_t>(s.size());
        for(int i=3;i>=0;--i)out.push_back(static_cast<std::uint8_t>(n>>(8*i)));
        for(unsigned char c:s)out.push_back(c);
    }
    return out;
}
static std::optional<Fields> decode(const Bytes& b){
    Fields out;std::size_t p=0;
    for(auto& s:out){
        if(b.size()-p<4)return std::nullopt;
        std::uint32_t n=0;
        for(int i=0;i<4;++i)n=(n<<8)|b[p++];
        if(n<1||n>256||n>b.size()-p)return std::nullopt;
        for(std::uint32_t i=0;i<n;++i){
            const auto c=b[p++];if(!printable(c))return std::nullopt;
            s.push_back(static_cast<char>(c));
        }
    }
    if(p!=b.size())return std::nullopt;
    return out;
}
int main(int argc,char** argv){
    check(argc==2);
    std::filesystem::create_directories(argv[1]);
    std::size_t trunc=0,suffix=0,sub=0;
    for(const std::string m:{"cart","tax"}){
        const auto f=fields(m);const auto b=encode(f).value();
        check(b.size()==(m=="cart"?141u:138u));
        check(decode(b)==f);
        std::ofstream out(std::filesystem::path(argv[1])/(m+".bin"),std::ios::binary);
        out.write(reinterpret_cast<const char*>(b.data()),static_cast<std::streamsize>(b.size()));
        out.close();check(out.good());
        for(std::size_t i=0;i<f.size();++i){auto changed=f;changed[i]+="x";check(encode(changed)!=b);}
        for(std::size_t n=0;n<b.size();++n){check(!decode(Bytes(b.begin(),b.begin()+n)));++trunc;}
        for(unsigned n=0;n<256;++n){auto changed=b;changed.push_back(static_cast<std::uint8_t>(n));check(!decode(changed));++suffix;}
        for(std::size_t i=0;i<b.size();++i)for(unsigned n=0;n<256;++n){
            auto changed=b;changed[i]=static_cast<std::uint8_t>(n);
            const auto d=decode(changed);if(d)check(encode(*d)==changed);++sub;
        }
    }
    auto a=fields("cart"),b=a;a[1]="a";a[2]="bc";b[1]="ab";b[2]="c";check(encode(a)!=encode(b));
    for(const auto& invalid:std::array<std::string,3>{"",std::string(257,'x'),"\xc3\xa9"}){
        auto f=fields("cart");f[1]=invalid;check(!encode(f));
    }
    Fields longest;longest.fill(std::string(256,'x'));
    const auto record=encode(longest).value();check(record.size()==2600&&decode(record)==longest);
    check(trunc==279&&suffix==512&&sub==71424);
    std::cout<<"FORGE_SLOT_REFERENCE_PASS golden=2 field_changes=20 truncations="<<trunc
             <<" suffixes="<<suffix<<" substitutions="<<sub<<"\n";
}
