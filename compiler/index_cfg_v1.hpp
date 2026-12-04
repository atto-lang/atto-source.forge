#pragma once
#include "compiler/call_native.hpp"
#include "compiler/index_declarations_v1.hpp"
#include <set>
#include <string>
#include <vector>

// Host-only projection of the verified callable module. No source reparse,
// interpretation, proof authorization, guest instrumentation or codegen changes.
namespace oresforge::index_cfg {
inline void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
inline std::string emit(std::string_view source, std::string_view unit) {
    require(index_unit_v1::logical_unit(unit), "invalid CFG logical unit");
    require(source.size() <= 1024u*1024u && !source.starts_with("\xef\xbb\xbf") &&
        source.find('\0') == std::string_view::npos, "invalid CFG source");
    const auto module = index_facts::checked_declarations(source); // shared identity and checked parser admission
    require(!module.functions.empty() && module.functions.size() <= 65 &&
        module.entry >= 0 && static_cast<std::size_t>(module.entry) < module.functions.size(),
        "invalid CFG function inventory");
    const auto& entry = module.functions.at(static_cast<std::size_t>(module.entry));
    require(entry.name == "main" && entry.parameters.empty(), "invalid CFG main");
    std::set<std::string> names;
    for (const auto& f : module.functions) {
        require(index_facts::identifier(f.name) && names.insert(f.name).second &&
            !f.returns_bool && !f.returns_scalar_result && !f.returns_scalar_option &&
            f.parameters.size() <= 16 &&
            std::none_of(f.boolean_parameters.begin(), f.boolean_parameters.end(), [](bool b){return b;}),
            "unsupported CFG signature");
    }
    std::string out = "{\"schema\":\"atto-index-scalar-cfg-v1\",\"producer\":\"atto-source.forge\",\"unit\":"+
        index_unit_v1::json_unit(unit)+",\"source_sha256\":\""+index_facts::source_digest(source)+
        "\",\"scope\":\"normal-flow-scalar-ssa\",\"functions\":[";
    std::size_t total_defs=0, total_uses=0;
    bool first_fn=true;
    for (const auto& f : module.functions) {
        if (!first_fn) out+=',';
        first_fn=false;
        out+="{\"name\":\""+f.name+"\",\"ret\":\"int\",\"entry\":\"b0\",\"params\":[";
        for(std::size_t i=0;i<f.parameters.size();++i) {
            if(i) out+=',';
            out+="\"int\"";
        }
        out+="],\"blocks\":[{\"id\":\"b0\",\"params\":[],\"ops\":[";
        std::size_t next=0;
        auto op=[&](const std::string& opcode,const std::string& payload) {
            require(++total_defs<=4096,"CFG definition budget");
            if(next) out+=',';
            const auto id=next++;
            out+="{\"id\":"+std::to_string(id)+",\"type\":\"int\",\"op\":\""+opcode+"\""+payload+"}";
            return id;
        };
        for(std::size_t i=0;i<f.parameters.size();++i)
            op("Argument",",\"integer\":\""+std::to_string(i)+"\"");
        std::vector<std::size_t> values;
        values.reserve(f.nodes.size());
        for(const auto& n:f.nodes) {
            std::size_t id=0;
            if(n.kind==calls::Kind::Parameter) {
                require(n.value>=0 && static_cast<std::size_t>(n.value)<f.parameters.size(),
                    "invalid CFG parameter");
                id=static_cast<std::size_t>(n.value);
            } else if(n.kind==calls::Kind::Constant) {
                id=op("ConstantI64",",\"integer\":\""+std::to_string(n.value)+"\"");
            } else if(n.kind==calls::Kind::Add || n.kind==calls::Kind::Sub || n.kind==calls::Kind::Mul || n.kind==calls::Kind::Div) {
                // All admitted prior values are integer scalars; the verified
                // callable emitter checks signed overflow and both division faults.
                require(n.children.size()==2 && total_uses<=16382,"invalid CFG arithmetic arity or budget");
                const auto left=n.children[0],right=n.children[1];
                require(left>=0 && right>=0 && static_cast<std::size_t>(left)<values.size() &&
                    static_cast<std::size_t>(right)<values.size(),"invalid CFG arithmetic operand");
                total_uses+=2;
                const char* opcode=n.kind==calls::Kind::Add?"CheckedAdd":
                    n.kind==calls::Kind::Sub?"CheckedSubtract":
                    n.kind==calls::Kind::Mul?"CheckedMultiply":"CheckedDivide";
                id=op(opcode,",\"left\":"+std::to_string(values.at(static_cast<std::size_t>(left)))+
                    ",\"right\":"+std::to_string(values.at(static_cast<std::size_t>(right))));
            } else if(n.kind==calls::Kind::Call) {
                require(n.callee>=0 && static_cast<std::size_t>(n.callee)<module.functions.size() &&
                    n.actual_labels.empty() && n.formal_sources.empty() && n.trailing_immediates.empty(),"unsupported CFG call mapping");
                const auto& target=module.functions.at(static_cast<std::size_t>(n.callee));
                require(target.name==n.name && target.parameters.size()==n.children.size(),"invalid CFG callee");
                std::string args="[";
                for(std::size_t i=0;i<n.children.size();++i) {
                    const auto child=n.children[i];
                    require(child>=0 && static_cast<std::size_t>(child)<values.size() &&
                        ++total_uses<=16384,"invalid CFG operand");
                    if(i) args+=',';
                    args+=std::to_string(values.at(static_cast<std::size_t>(child)));
                }
                id=op("Call",",\"target\":\""+target.name+"\",\"args\":"+args+"]");
            } else {
                throw std::runtime_error("unsupported CFG expression opcode");
            }
            values.push_back(id);
        }
        require(f.result>=0 && static_cast<std::size_t>(f.result)<values.size() &&
            ++total_uses<=16384,"invalid CFG return");
        out+="],\"term\":{\"op\":\"return\",\"value\":"+
            std::to_string(values.at(static_cast<std::size_t>(f.result)))+"}}]}";
        require(out.size()<=1024u*1024u,"CFG output budget");
    }
    out+="]}\n";
    require(out.size()<=1024u*1024u,"CFG output budget");
    return out;
}
}
