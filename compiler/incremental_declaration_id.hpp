#pragma once
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
namespace oresforge::decl_identity_v1 {
using S = std::string_view;
using Seq = std::vector<S>;
inline void need(bool ok) { if (!ok) throw std::invalid_argument("invalid declaration identity"); }
inline bool alpha(unsigned char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
inline void text(S s, size_t max) {
    need(!s.empty() && s.size() <= max);
    for (size_t i=0; i<s.size();) {
        auto a=static_cast<unsigned char>(s[i++]);
        if (a<128) { need(a>=32 && a!=127); continue; }
        unsigned n; uint32_t cp, min;
        if (a>=0xc2 && a<=0xdf) { n=1; cp=a&31u; min=0x80; }
        else if (a>=0xe0 && a<=0xef) { n=2; cp=a&15u; min=0x800; }
        else if (a>=0xf0 && a<=0xf4) { n=3; cp=a&7u; min=0x10000; }
        else throw std::invalid_argument("invalid UTF-8 lead");
        need(n<=s.size()-i);
        for (unsigned j=0;j<n;++j) {
            auto b=static_cast<unsigned char>(s[i++]); need((b&0xc0u)==0x80u); cp=(cp<<6)|(b&63u);
        }
        need(cp>=min && cp<=0x10ffff && !(cp>=0xd800 && cp<=0xdfff));
    }
}
inline bool scope_valid(S s, bool file) {
    if (file && (!s.ends_with(".atto") || s.find_first_of("\\:")!=S::npos)) return false;
    size_t p=0;
    while (true) {
        size_t q=s.find(file?'/':'.',p); auto part=s.substr(p,q==S::npos?S::npos:q-p);
        if (part.empty() || part=="." || part=="..") return false;
        if (!file) {
            if (!alpha(static_cast<unsigned char>(part.front()))) return false;
            for (char raw:part) { auto c=static_cast<unsigned char>(raw); if (!alpha(c) && !(c>='0' && c<='9')) return false; }
        }
        if (q==S::npos) return true;
        p=q+1;
    }
}
inline std::string encode(S pkg,S scope_kind,S scope,const Seq& enclosing,S kind,S name,const Seq& overload) {
    text(pkg,512); text(scope,4096); text(name,512);
    need(scope_kind=="namespace" || scope_kind=="file"); bool file=scope_kind=="file"; need(scope_valid(scope,file));
    need(kind=="function" || kind=="method" || kind=="constructor" || kind=="type" || kind=="field" || kind=="actor" || kind=="constant");
    std::string out("atto.incremental.decl-id.v1\0",28);
    auto push=[&](S b){need(b.size()<=65536-out.size());out.append(b);};
    auto count=[&](size_t n){need(n<=65536);char b[4]={static_cast<char>(n>>24),static_cast<char>(n>>16),static_cast<char>(n>>8),static_cast<char>(n)};push(S(b,4));};
    auto field=[&](S b){text(b,4096);count(b.size());push(b);};
    auto list=[&](const Seq& v){need(v.size()<=128);count(v.size());for(auto b:v)field(b);};
    field(pkg);push(file?"F":"N");field(scope);list(enclosing);field(kind);field(name);list(overload);return out;
}
}
