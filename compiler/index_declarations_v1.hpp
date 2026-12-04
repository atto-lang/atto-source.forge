#pragma once
#include "compiler/call_native.hpp"
#include "compiler/index_sha256.hpp"
#include "compiler/index_unit_v1.hpp"
#include <algorithm>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include <utility>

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
// Host-only position-free projection of the verified callable node tree.
// Discard the entire provisional body on an unsupported node or call form.
inline std::string tail(){return ",\"line\":0,\"col\":0,\"guard\":null}\n";}
inline void flow(std::string& out,const std::string& fn,const std::string& dst,
                 const std::string& src,const char* rel){
    out+="{\"kind\":\"flow\",\"fn\":\""+fn+"\",\"dst\":\""+dst+
         "\",\"src\":\""+src+"\",\"rel\":\""+rel+"\""+tail();
}
inline bool reads(const calls::Function& f,int index,const std::string& id,
                  std::vector<std::string>& keys,std::string& out,
                  unsigned& visited,unsigned depth=0,const std::map<int,std::string>& scope={}){
    using K=calls::Kind;
    if(depth>32||++visited>4096||out.size()>4u*1024u*1024u||
       index<0||static_cast<std::size_t>(index)>=f.nodes.size())return false;
    const auto& n=f.nodes[static_cast<std::size_t>(index)];
    if(n.kind==K::Constant)return n.children.empty();
    if(n.kind==K::Parameter){
        if(!n.children.empty()||n.value<0||static_cast<std::size_t>(n.value)>=f.parameters.size())return false;
        const auto key=id+"#"+f.parameters[static_cast<std::size_t>(n.value)]+"@0";
        out+="{\"kind\":\"ref\",\"fn\":\""+id+"\",\"binding\":\""+key+"\",\"access\":\"read\""+tail();
        if(std::find(keys.begin(),keys.end(),key)==keys.end())keys.push_back(key);
        return true;
    }
    if(n.kind==K::IntLocal){
        if(!n.children.empty()||n.value<0||static_cast<std::size_t>(n.value)>=f.nodes.size())return false;
        const auto found=scope.find(static_cast<int>(n.value));
        if(found==scope.end())return false;
        const auto& key=found->second;
        out+="{\"kind\":\"ref\",\"fn\":\""+id+"\",\"binding\":\""+key+"\",\"access\":\"read\""+tail();
        if(std::find(keys.begin(),keys.end(),key)==keys.end())keys.push_back(key);
        return true;
    }
    if(n.kind==K::Add||n.kind==K::Sub||n.kind==K::Mul)
        return n.children.size()==2&&reads(f,n.children[0],id,keys,out,visited,depth+1,scope)&&
            reads(f,n.children[1],id,keys,out,visited,depth+1,scope);
    return false;
}
inline bool body_facts(const calls::Module& m,const calls::Function& f,
                       const std::string& id,std::string& result){
    using K=calls::Kind;
    if(f.returns_bool||f.returns_scalar_option||f.returns_scalar_result||f.result<0||static_cast<std::size_t>(f.result)>=f.nodes.size())return false;
    std::string out;unsigned visited=0;
    std::map<int,std::string> scope;
    std::map<std::string,int> latest_mutable;
    std::set<std::string> names(f.parameters.begin(),f.parameters.end());
    int current=f.result;
    while(f.nodes.at(static_cast<std::size_t>(current)).kind==K::BindInt){
        if(++visited>4096||out.size()>4u*1024u*1024u)return false;
        const auto& bind=f.nodes.at(static_cast<std::size_t>(current));
        const auto meta=f.index_local_names.find(current);
        const auto provenance=f.index_local_kinds.find(current);
        if(meta==f.index_local_names.end()||provenance==f.index_local_kinds.end()||
           !identifier(meta->second)||bind.children.size()!=2)return false;
        const int init=bind.children[0],suffix=bind.children[1];
        if(init<0||suffix<0||init>=current||suffix>=current||scope.contains(init))return false;
        const auto& name=meta->second;
        const auto key=id+"#"+name+"@0";
        const auto operation=provenance->second;
        const auto prior=latest_mutable.find(name);
        if(operation==calls::IndexLocalKind::Set){
            if(prior==latest_mutable.end()||!scope.contains(prior->second)||scope.at(prior->second)!=key)return false;
        }else if(operation==calls::IndexLocalKind::Immutable||operation==calls::IndexLocalKind::Mutable){
            if(!names.insert(name).second)return false;
            out+="{\"kind\":\"binding\",\"id\":\""+key+"\",\"fn\":\""+id+
                "\",\"name\":\""+name+"\",\"type\":\"int\",\"mutable\":"+
                (operation==calls::IndexLocalKind::Mutable?"true":"false")+
                ",\"role\":\"local\",\"param_index\":null,\"line\":0,\"col\":0}\n";
        }else return false;
        std::vector<std::string> keys;
        if(!reads(f,init,id,keys,out,visited,0,scope))return false;
        const auto kind=f.nodes.at(static_cast<std::size_t>(init)).kind;
        for(const auto& src:keys)flow(out,id,key,src,(kind==K::Parameter||kind==K::IntLocal)?"COPIED_FROM":"DERIVED_FROM");
        out+="{\"kind\":\"ref\",\"fn\":\""+id+"\",\"binding\":\""+key+"\",\"access\":\"write\""+tail();
        if(operation==calls::IndexLocalKind::Set)scope.erase(prior->second);
        if(operation!=calls::IndexLocalKind::Immutable)latest_mutable[name]=init;
        scope.emplace(init,key);
        current=suffix;
    }
    const auto& root=f.nodes.at(static_cast<std::size_t>(current));
    if(root.kind==K::Call){
        if(root.callee<0||static_cast<std::size_t>(root.callee)>=m.functions.size()||
           !root.actual_labels.empty()||!root.trailing_immediates.empty())return false;
        // Parser retains the checked formal-to-source map even for positional calls.
        if(!root.formal_sources.empty()){
            if(root.formal_sources.size()!=root.children.size())return false;
            for(std::size_t i=0;i<root.formal_sources.size();++i)
                if(root.formal_sources[i]!=i)return false;
        }
        const auto& target=m.functions[static_cast<std::size_t>(root.callee)];
        if(target.returns_bool||target.returns_scalar_option||target.returns_scalar_result||
           root.children.size()!=target.parameters.size()||
           names.contains(target.name))return false;
        const auto callee=target.name+"/"+std::to_string(target.parameters.size());
        std::string args="[";
        for(std::size_t i=0;i<root.children.size();++i){
            std::vector<std::string> keys;
            if(!reads(f,root.children[i],id,keys,out,visited,0,scope))return false;
            const auto kind=f.nodes[static_cast<std::size_t>(root.children[i])].kind;
            bool direct=kind==K::Parameter||kind==K::IntLocal;
            if(i)args+=",";
            args+="{\"reads\":[";
            for(std::size_t j=0;j<keys.size();++j){
                if(j)args+=",";
                args+="\""+keys[j]+"\"";
                flow(out,id,callee+"#param"+std::to_string(i),keys[j],direct?"PASSED_AS":"PASSED_DERIVED");
            }
            args+=std::string("],\"direct\":")+(direct?"true}":"false}");
        }
        out+="{\"kind\":\"call\",\"fn\":\""+id+"\",\"callee\":\""+callee+
            "\",\"call_kind\":\"call\",\"certainty\":\"EXACT\",\"args\":"+args+"]"+tail();
        flow(out,id,id+"#return",callee+"#return","RETURNED_FROM");
    }else{
        std::vector<std::string> keys;
        if(!reads(f,current,id,keys,out,visited,0,scope))return false;
        for(const auto& key:keys)flow(out,id,id+"#return",key,(root.kind==K::Parameter||root.kind==K::IntLocal)?"COPIED_FROM":"DERIVED_FROM");
    }
    if(out.size()>4u*1024u*1024u)return false;
    result=std::move(out);return true;
}
inline calls::Module checked_declarations(std::string_view source,bool cfg_versions=false) {
    if(source.starts_with("\xef\xbb\xbf") || source.find('\0')!=std::string_view::npos)
        throw std::runtime_error("BOM/NUL source not admitted");
    auto m=cfg_versions?calls::parse_index_cfg_root(source):calls::parse_index_root(source);
    const auto& main=m.functions.at(static_cast<std::size_t>(m.entry));
    if(!main.parameters.empty() || main.returns_bool || main.returns_scalar_result || main.returns_scalar_option)
        throw std::runtime_error("index profile requires main(): int");
    // No sum return or inferred facts about body/effects in this profile.
    if(m.functions.size()>512) throw std::runtime_error("oversized declaration inventory");
    std::set<std::string> names;
    for(const auto& f:m.functions) {
        const std::set<std::string> params(f.parameters.begin(),f.parameters.end());
        if(!names.insert(f.name).second || f.parameters.size()>128 || params.size()!=f.parameters.size() || !identifier(f.name) || f.returns_scalar_result || f.returns_scalar_option ||
            (!cfg_versions && std::any_of(f.boolean_parameters.begin(),f.boolean_parameters.end(),[](bool b){return b;})) ||
            (!f.boolean_parameters.empty() && f.boolean_parameters.size()!=f.parameters.size()) ||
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
        "\",\"compiler\":\"atto-source.forge\",\"compiler_version\":\"forge-native-scalar-body-v1\""
        ",\"compiler_git_sha\":null,\"outcome\":\"accepted\",\"diagnostic\":null,\"precision\":\"none\",\"lines\":"+
        std::to_string(lines)+"}\n";
    std::set<std::string> ids;
    for(const auto& f:m.functions){
        // Interpolated strings are restricted ASCII identifiers or decimal counts.
        const auto arity=std::to_string(f.parameters.size());
        const auto id=f.name+"/"+arity;
        if(!ids.insert(id).second) throw std::runtime_error("duplicate function identity");
        const std::string ret=f.returns_bool?"bool":"int";
        std::string body;
        const bool projected=body_facts(m,f,id,body);
        out+="{\"kind\":\"function\",\"id\":\""+id+"\",\"qname\":\""+f.name+
            "\",\"arity\":"+arity+",\"owner\":\"top\",\"ret\":\""+ret+
            "\",\"suspends\":false,\"line\":0,\"col\":0,\"end_line\":0,\"coverage\":\"partial\""
            ",\"gaps\":[\""+std::string(projected?"control-and-sites-not-exported":"body-not-exported")+
            "\",\"spans-not-exported\"],\"rejected\":null}\n";
        for(std::size_t i=0;i<f.parameters.size();++i){
            const auto& name=f.parameters[i];
            out+="{\"kind\":\"binding\",\"id\":\""+id+"#"+name+"@0\",\"fn\":\""+id+
                "\",\"name\":\""+name+"\",\"type\":\"int\",\"mutable\":false,\"role\":\"param\",\"param_index\":"+
                std::to_string(i)+",\"line\":0,\"col\":0}\n";
        }
        if(projected)out+=body;
        if(out.size()>16u*1024u*1024u)throw std::runtime_error("index fact stream exceeds budget");
    }
    return out;
}
}
