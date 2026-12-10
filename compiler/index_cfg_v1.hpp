#pragma once
#include "compiler/call_native.hpp"
#include "compiler/index_declarations_v1.hpp"
#include "compiler/index_cfg_receipt_budget_v1.hpp"
#include <set>
#include <functional>
#include <string>
#include <vector>

// Host-only projection of the verified callable module. No source reparse,
// interpretation, proof authorization, guest instrumentation or codegen changes.
namespace oresforge::index_cfg {
inline void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
inline std::string emit(std::string_view source, std::string_view unit) {
    require(index_cfg_budget_v1::quoted_key_fits(unit), "CFG output budget");
    require(index_unit_v1::logical_unit(unit), "invalid CFG logical unit");
    require(source.size() <= 1024u*1024u && !source.starts_with("\xef\xbb\xbf") &&
        source.find('\0') == std::string_view::npos, "invalid CFG source");
    const auto module = index_facts::checked_declarations(source,true); // shared identity and checked parser admission
    require(!module.functions.empty() && module.functions.size() <= 65 &&
        module.entry >= 0 && static_cast<std::size_t>(module.entry) < module.functions.size(),
        "invalid CFG function inventory");
    const auto& entry = module.functions.at(static_cast<std::size_t>(module.entry));
    require(entry.name == "main" && entry.parameters.empty(), "invalid CFG main");
    std::set<std::string> names;
    for (const auto& f : module.functions) {
        require(index_facts::identifier(f.name) && names.insert(f.name).second &&
            !f.returns_bool && !f.returns_scalar_result && !f.returns_scalar_option &&
            f.parameters.size() <= 16,
            "unsupported CFG signature");
    }
    std::string out = "{\"schema\":\"atto-index-scalar-cfg-v1\",\"producer\":\"atto-source.forge\",\"unit\":"+
        index_unit_v1::json_unit(unit)+",\"source_sha256\":\""+index_facts::source_digest(source)+
        "\",\"scope\":\"normal-flow-scalar-ssa\",\"functions\":[";
    std::size_t total_defs=0, total_uses=0,total_blocks=0;
    auto bool_param=[](const calls::Function& f,std::size_t i){return !f.boolean_parameters.empty()&&f.boolean_parameters.at(i);};
    bool first_fn=true;
    for (const auto& f : module.functions) {
        if (!first_fn) out+=',';
        first_fn=false;
        out+="{\"name\":\""+f.name+"\",\"ret\":\"int\",\"entry\":\"b0\",\"params\":[";
        for(std::size_t i=0;i<f.parameters.size();++i) {
            if(i) out+=',';
            out+=bool_param(f,i)?"\"bool\"":"\"int\"";
        }
        const bool has_branch=std::any_of(f.nodes.begin(),f.nodes.end(),[](const auto& n){
            return n.kind==calls::Kind::If||n.kind==calls::Kind::Ternary;
        });
        const bool has_bindings=std::any_of(f.nodes.begin(),f.nodes.end(),[](const auto& n){
            return n.kind==calls::Kind::BindInt;
        });
        const bool conditional=has_branch||has_bindings||std::any_of(f.boolean_parameters.begin(),f.boolean_parameters.end(),[](bool b){return b;}) ||
            std::any_of(f.nodes.begin(),f.nodes.end(),[](const auto& n){
                return n.kind==calls::Kind::Boolean||n.kind==calls::Kind::BoolParameter;
            });
        if(conditional) {
            struct Value { std::size_t id; bool boolean; };
            struct Block { std::vector<std::string> params,ops; std::string term; };
            std::vector<Block> blocks;
            std::size_t next=0,current=0;
            auto join=[](const std::vector<std::string>& rows){
                std::string s;for(const auto& row:rows){if(!s.empty())s+=',';s+=row;}return s;
            };
            auto block=[&](){
                require(++total_blocks<=128,"CFG block budget");
                blocks.emplace_back();return blocks.size()-1;
            };
            auto emit=[&](const char* opcode,std::string extra,bool boolean=false){
                require(++total_defs<=4096,"CFG definition budget");
                Value v{next++,boolean};
                blocks[current].ops.push_back("{\"id\":"+std::to_string(v.id)+",\"type\":\""+
                    (boolean?"bool":"int")+"\",\"op\":\""+opcode+"\""+extra+"}");
                return v;
            };
            auto uses=[&](std::size_t n){require(n<=16384-total_uses,"CFG use budget");total_uses+=n;};
            auto edge=[](std::size_t b,std::string args=""){
                return "{\"target\":\"b"+std::to_string(b)+"\",\"args\":["+args+"]}";
            };
            auto term=[&](std::size_t b,std::string t){
                require(blocks[b].term.empty(),"duplicate CFG terminator");blocks[b].term=std::move(t);
            };
            block();
            for(std::size_t k=0;k<f.parameters.size();++k)
                emit("Argument",",\"integer\":\""+std::to_string(k)+"\"",bool_param(f,k));
            // Every node must be within the restricted checked profile, even
            // dormant nodes. Do not turn an unsupported effect into evidence.
            using K=calls::Kind;
            for(const auto& n:f.nodes){
                switch(n.kind){
                    case K::Call:require(!has_branch&&!has_bindings,"unsupported CFG conditional/binding call");break;
                    case K::Parameter:case K::BoolParameter:case K::Constant:case K::Boolean:case K::If:case K::Ternary:
                    case K::BindInt:case K::IntLocal:
                    case K::Add:case K::Sub:case K::Mul:case K::Div:case K::Less:case K::LessEqual:
                    case K::Greater:case K::GreaterEqual:case K::Equal:case K::NotEqual:case K::Not:break;
                    default:throw std::runtime_error("unsupported conditional CFG node");
                }
            }
            // Lexical environment keyed by verified initializer node, never by name.
            std::map<int,Value> locals;
            std::size_t work=0;
            std::function<Value(int,unsigned)> lower=[&](int at,unsigned depth)->Value{
                require(depth<128&&++work<=16384&&at>=0&&static_cast<std::size_t>(at)<f.nodes.size(),"CFG tree budget");
                const auto& n=f.nodes.at(static_cast<std::size_t>(at));
                if(n.kind==K::Parameter||n.kind==K::BoolParameter){
                    require(n.value>=0&&static_cast<std::size_t>(n.value)<f.parameters.size(),"CFG parameter");
                    const auto i=static_cast<std::size_t>(n.value);
                    const bool boolean=bool_param(f,i);
                    require(boolean==(n.kind==K::BoolParameter),"CFG parameter type");
                    return {i,boolean};
                }
                if(n.kind==K::Call){
                    // Keep calls inside conditional trees outside this pilot.
                    require(!has_branch&&!has_bindings,"unsupported CFG conditional call");
                    require(n.callee>=0&&static_cast<std::size_t>(n.callee)<module.functions.size()&&
                        n.actual_labels.empty()&&n.formal_sources.empty()&&n.trailing_immediates.empty(),"unsupported CFG call mapping");
                    const auto& target=module.functions.at(static_cast<std::size_t>(n.callee));
                    require(target.name==n.name&&target.parameters.size()==n.children.size()&&
                        !target.returns_bool&&!target.returns_scalar_result&&!target.returns_scalar_option,"CFG call signature");
                    std::string args;
                    for(std::size_t i=0;i<n.children.size();++i){
                        auto v=lower(n.children[i],depth+1);
                        require(v.boolean==bool_param(target,i),"CFG call operand type");
                        if(i)args+=',';
                        args+=std::to_string(v.id);
                    }
                    uses(n.children.size());
                    return emit("Call",",\"target\":\""+target.name+"\",\"args\":["+args+"]");
                }
                if(n.kind==K::Constant)return emit("ConstantI64",",\"integer\":\""+std::to_string(n.value)+"\"");
                if(n.kind==K::Boolean){
                    require(n.value==0||n.value==1,"CFG bool literal");
                    return emit("ConstantBool",n.value?",\"boolean\":true":",\"boolean\":false",true);
                }
                if(n.kind==K::IntLocal){
                    require(n.children.empty()&&n.value>=0&&static_cast<std::uint64_t>(n.value)<f.nodes.size(),"CFG local reference");
                    const auto it=locals.find(static_cast<int>(n.value));
                    require(it!=locals.end(),"CFG local dominance");
                    return it->second;
                }
                if(n.kind==K::BindInt){
                    require(n.children.size()==2,"CFG binding arity");
                    const int init=n.children[0];
                    auto v=lower(init,depth+1);
                    require(!v.boolean&&locals.emplace(init,v).second,"CFG initializer identity");
                    auto result=lower(n.children[1],depth+1);
                    require(locals.erase(init)==1,"CFG binding retirement");
                    return result;
                }
                if(n.kind==K::If||n.kind==K::Ternary){
                    require(n.children.size()==3,"CFG condition arity");
                    auto c=lower(n.children[0],depth+1);require(c.boolean,"CFG condition type");
                    auto from=current,y=block(),z=block();uses(1);
                    term(from,"{\"op\":\"branch\",\"condition\":"+std::to_string(c.id)+",\"yes\":"+edge(y)+",\"no\":"+edge(z)+"}");
                    current=y;auto a=lower(n.children[1],depth+1);auto ye=current;
                    current=z;auto b=lower(n.children[2],depth+1);auto ze=current;
                    require(!a.boolean&&!b.boolean,"CFG join type");
                    auto j=block();uses(2);
                    term(ye,"{\"op\":\"jump\",\"edge\":"+edge(j,std::to_string(a.id))+"}");
                    term(ze,"{\"op\":\"jump\",\"edge\":"+edge(j,std::to_string(b.id))+"}");
                    require(++total_defs<=4096,"CFG definition budget");Value v{next++,false};
                    blocks[j].params.push_back("{\"id\":"+std::to_string(v.id)+",\"type\":\"int\"}");
                    current=j;return v;
                }
                if(n.kind==K::Not){
                    require(n.children.size()==1,"CFG not arity");auto a=lower(n.children[0],depth+1);
                    require(a.boolean,"CFG not type");uses(1);
                    return emit("BoolNot",",\"left\":"+std::to_string(a.id),true);
                }
                require(n.children.size()==2,"CFG binary arity");
                auto a=lower(n.children[0],depth+1);auto b=lower(n.children[1],depth+1);
                require(!a.boolean&&!b.boolean,"CFG binary type");uses(2);
                const char* opcode=nullptr;bool boolean=false;
                switch(n.kind){
                    case K::Add:opcode="CheckedAdd";break;case K::Sub:opcode="CheckedSubtract";break;
                    case K::Mul:opcode="CheckedMultiply";break;case K::Div:opcode="CheckedDivide";break;
                    case K::Less:opcode="LessThanI64";boolean=true;break;
                    case K::LessEqual:opcode="LessThanOrEqualI64";boolean=true;break;
                    case K::Greater:opcode="GreaterThanI64";boolean=true;break;
                    case K::GreaterEqual:opcode="GreaterThanOrEqualI64";boolean=true;break;
                    case K::Equal:opcode="EqualI64";boolean=true;break;
                    case K::NotEqual:opcode="NotEqualI64";boolean=true;break;
                    default:throw std::runtime_error("unsupported CFG binary");
                }
                return emit(opcode,",\"left\":"+std::to_string(a.id)+",\"right\":"+std::to_string(b.id),boolean);
            };
            auto result=lower(f.result,0);require(!result.boolean&&locals.empty(),"CFG return type or live binding");uses(1);
            term(current,"{\"op\":\"return\",\"value\":"+std::to_string(result.id)+"}");
            out+="],\"blocks\":[";
            for(std::size_t k=0;k<blocks.size();++k){
                const auto& b=blocks[k];require(!b.term.empty(),"unterminated CFG block");
                if(k)out+=',';
                out+="{\"id\":\"b"+std::to_string(k)+"\",\"params\":["+join(b.params)+"],\"ops\":["+join(b.ops)+"],\"term\":"+b.term+"}";
            }
            out+="]}";
            require(out.size()<=index_cfg_budget_v1::limit,"CFG output budget");
            continue;
        }
        require(++total_blocks<=128,"CFG block budget");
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
        require(out.size()<=index_cfg_budget_v1::limit,"CFG output budget");
    }
    out+="]}\n";
    require(out.size()<=index_cfg_budget_v1::limit,"CFG output budget");
    return out;
}
}
