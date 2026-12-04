#pragma once
#include "compiler/call_native.hpp"
#include "compiler/index_sha256.hpp"
#include "compiler/index_unit_v1.hpp"
#include <algorithm>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>

namespace oresforge::index_facts {
inline bool letter(char c) {
    return (c>='A' && c<='Z') || (c>='a' && c<='z') || c=='_';
}
inline bool digit(char c) { return c>='0' && c<='9'; }
inline bool identifier(std::string_view s) {
    return !s.empty() && s.size()<=128 && letter(s.front()) &&
        std::all_of(s.begin(),s.end(),[](char c){return letter(c)||digit(c);});
}
inline bool logical_unit(std::string_view s) {
    return index_unit_v1::logical_unit(s);
}
inline calls::Module checked_declarations(std::string_view source) {
    if(source.starts_with("\xef\xbb\xbf") || source.find('\0')!=std::string_view::npos)
        throw std::runtime_error("BOM/NUL source not admitted");
    auto m=calls::parse_index_root(source);
    const auto& main=m.functions.at(static_cast<std::size_t>(m.entry));
    if(!main.parameters.empty() || main.returns_bool || main.returns_scalar_result || main.returns_scalar_option)
        throw std::runtime_error("index profile requires main(): int");
    // No sum return or inferred facts about body/effects in this profile.
    if(m.functions.size()>512) throw std::runtime_error("oversized declaration inventory");
    std::set<std::string> names;
    for(const auto& f:m.functions) {
        const std::set<std::string> params(f.parameters.begin(),f.parameters.end());
        if(!names.insert(f.name).second || f.parameters.size()>128 || params.size()!=f.parameters.size() || !identifier(f.name) || f.returns_scalar_result || f.returns_scalar_option ||
            std::any_of(f.boolean_parameters.begin(),f.boolean_parameters.end(),[](bool b){return b;}) ||
            !std::all_of(f.parameters.begin(),f.parameters.end(),identifier))
            throw std::runtime_error("unsupported declaration metadata");
    }
    return m;
}
inline std::string emit(std::string_view source, std::string_view unit) {
    if(!logical_unit(unit)) throw std::runtime_error("invalid logical unit path");
    const auto m=checked_declarations(source);
    const auto digest=source_digest(source);
    const auto lines=std::count(source.begin(),source.end(),'\n')+
        (!source.empty()&&source.back()!='\n'?1:0);
    std::string out="{\"kind\":\"unit\",\"schema\":\"atto-index-facts-v1\",\"unit\":"+
        index_unit_v1::json_unit(unit)+",\"source_sha256\":\""+digest+
        "\",\"compiler\":\"atto-source.forge\",\"compiler_version\":\"forge-native-declarations-v1\""
        ",\"compiler_git_sha\":null,\"outcome\":\"accepted\",\"diagnostic\":null,\"precision\":\"none\",\"lines\":"+
        std::to_string(lines)+"}\n";
    std::set<std::string> ids;
    for(const auto& f:m.functions){
        // Interpolated strings are restricted ASCII identifiers or decimal counts.
        const auto arity=std::to_string(f.parameters.size());
        const auto id=f.name+"/"+arity;
        if(!ids.insert(id).second) throw std::runtime_error("duplicate function identity");
        const std::string ret=f.returns_bool?"bool":"int";
        out+="{\"kind\":\"function\",\"id\":\""+id+"\",\"qname\":\""+f.name+
            "\",\"arity\":"+arity+",\"owner\":\"top\",\"ret\":\""+ret+
            "\",\"suspends\":false,\"line\":0,\"col\":0,\"end_line\":0,\"coverage\":\"partial\""
            ",\"gaps\":[\"body-not-exported\",\"spans-not-exported\"],\"rejected\":null}\n";
        for(std::size_t i=0;i<f.parameters.size();++i){
            const auto& name=f.parameters[i];
            out+="{\"kind\":\"binding\",\"id\":\""+id+"#"+name+"@0\",\"fn\":\""+id+
                "\",\"name\":\""+name+"\",\"type\":\"int\",\"mutable\":false,\"role\":\"param\",\"param_index\":"+
                std::to_string(i)+",\"line\":0,\"col\":0}\n";
        }
    }
    return out;
}
}
