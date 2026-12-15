#include "index_cfg_receipt_budget_v1.hpp"
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
namespace budget = oresforge::index_cfg_budget_v1;
static void require(bool p) { if (!p) throw std::runtime_error("budget mismatch"); }
static std::string utf8(std::uint32_t cp) {
    std::string s;
    auto byte = [&](std::uint32_t v) { s.push_back(static_cast<char>(v)); };
    if (cp <= 0x7f) byte(cp);
    else if (cp <= 0x7ff) { byte(0xc0 | (cp >> 6)); byte(0x80 | (cp & 63)); }
    else if (cp <= 0xffff) { byte(0xe0 | (cp >> 12)); byte(0x80 | ((cp >> 6) & 63)); byte(0x80 | (cp & 63)); }
    else { byte(0xf0 | (cp >> 18)); byte(0x80 | ((cp >> 12) & 63)); byte(0x80 | ((cp >> 6) & 63)); byte(0x80 | (cp & 63)); }
    return s;
}
static std::size_t serialized(const std::string& key) {
    std::string wire = key;
    for (std::size_t i = 0; (i = wire.find('"', i)) != std::string::npos; i += 2)
        wire.insert(i, 1, '\\');
    return ("\"" + wire + "\"\n").size();
}
int main() {
    std::uint64_t scalars=0, comparisons=0, mutant=0;
    for (std::uint32_t cp=0; cp<=0x10ffff; ++cp) {
        if (cp<=31 || (cp>=127 && cp<=159) || (cp>=0xd800 && cp<=0xdfff) || cp==58 || cp==92) continue;
        const auto key="a"+utf8(cp)+"b";
        auto n=serialized(key);
        for (std::size_t cap=n-1;cap<=n+1;++cap) {
            const bool expected=n<=cap;
            require(budget::quoted_key_fits(key,cap)==expected);
            mutant+= (key.size()+3<=cap)!=expected;
            ++comparisons;
        }
        ++scalars;
    }
    const auto L=budget::limit;
    for (const auto& key:{std::string(L-3,'x'),std::string((L-3)/2,'"')+"x"}) {
        require(serialized(key)==L && budget::quoted_key_fits(key));
        require(!budget::quoted_key_fits(key+"x"));
    }
    require(!budget::quoted_key_fits("x",0));
    require(!budget::quoted_key_fits("x",2));
    require(!budget::quoted_key_fits("x",3));
    require(budget::quoted_key_fits("x",4));
    require(budget::quoted_key_fits("\"",std::numeric_limits<std::size_t>::max()));
    require(scalars==1111997 && comparisons==3335991 && mutant==1);
    std::cout<<"FORGE_CFG_KEY_BUDGET_PASS scalars="<<scalars<<" comparisons="<<comparisons<<" raw_only_mutant="<<mutant<<" boundary=9\n";
}
