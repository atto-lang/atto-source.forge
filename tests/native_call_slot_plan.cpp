#include "compiler/call_native.hpp"
#include "immutable_local_model.hpp"
#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <vector>
using namespace oresforge;
using namespace oresforge::calls;
namespace {
void require(bool ok, std::string_view why) {
    if (!ok) throw std::runtime_error(std::string(why));
}
Node& call(Module& m) {
    auto& nodes=m.functions.at(static_cast<std::size_t>(m.entry)).nodes;
    auto i=std::find_if(nodes.begin(),nodes.end(),[](const Node& n){return n.kind==Kind::Call;});
    require(i!=nodes.end(),"missing call node");
    return *i;
}
template<class F> void rejects(F&& f,std::string_view diagnostic) {
    try {f();} catch(const std::runtime_error& e) {
        require(std::string_view(e.what()).find(diagnostic)!=std::string_view::npos,e.what());
        return;
    }
    throw std::runtime_error("invalid checked slot plan was accepted");
}
template<class F> void invalid(const Module& source,F mutate,std::string_view diagnostic) {
    auto copy=source;
    mutate(copy);
    rejects([&]{verify(copy);},diagnostic);
    rejects([&]{(void)interpret(copy,{});},diagnostic);
    rejects([&]{(void)emit_asm(copy,Arch::X86_64);},diagnostic);
}
}
int main() {
    auto m=parse("fnc f(a:int,b:int):int{return a*10+b;} fnc main():int{return f(b:2,a=4);}");
    const auto& plan=call(m);
    require(plan.actual_labels==std::vector<std::string>{"b","a"},"lexical labels");
    require(plan.formal_sources==std::vector<std::size_t>{1,0},"formal permutation");
    require(interpret(m,{})==42,"checked call result");
    require(!emit_asm(m,Arch::X86_64).empty(),"valid assembly");
    invalid(m,[](Module& x){call(x).formal_sources={0,1};},"invalid callable slot permutation");
    invalid(m,[](Module& x){call(x).formal_sources={0,0};},"invalid callable slot permutation");
    invalid(m,[](Module& x){call(x).formal_sources={2,0};},"invalid callable slot permutation");
    invalid(m,[](Module& x){call(x).formal_sources.clear();},"invalid callable slot permutation");
    invalid(m,[](Module& x){call(x).actual_labels={"b","b"};},"duplicate argument binding");
    invalid(m,[](Module& x){call(x).actual_labels={"z","a"};},"unknown named argument");
    invalid(m,[](Module& x){call(x).actual_labels={"b",""};},"positional argument cannot follow");
    invalid(m,[](Module& x){call(x).actual_labels={"b"};},"invalid named actual metadata");
    invalid(m,[](Module& x){call(x).actual_labels.clear();},"invalid callable slot permutation");
    invalid(m,[](Module& x){auto& n=x.functions.at(static_cast<std::size_t>(x.entry)).nodes.front();n.formal_sources={0};},"unexpected callable target or slot metadata");
    std::cout<<"FORGE_NATIVE_CALL_SLOT_PLAN_PASS mutations=10 boundaries=30\n";
    const auto locals=parse("fnc main():int { const x=20; val int y=x+1; return y+y; }");
    require(interpret(locals,{})==42,"immutable local value");
    require(!emit_asm(locals,Arch::X86_64).empty(),"immutable local assembly");
    const auto lazy=parse("fnc main():int { if true then return 42; fi const x=9223372036854775807+1; return x; }");
    require(interpret(lazy,{})==42,"skipped initializer must not overflow");
    const auto eager=parse("fnc main():int { const x=9223372036854775807+1; return 42; }");
    rejects([&]{(void)interpret(eager,{});},"overflow");
    auto find_local=[](Module& x)->Node& {
        auto& nodes=x.functions.at(static_cast<std::size_t>(x.entry)).nodes;
        auto it=std::find_if(nodes.rbegin(),nodes.rend(),[](const Node& n){return n.kind==Kind::IntLocal;});
        require(it!=nodes.rend(),"missing immutable read");
        return *it;
    };
    invalid(locals,[&](Module& x){find_local(x).value=-1;},"invalid immutable int local source");
    invalid(locals,[&](Module& x){find_local(x).value=999;},"invalid immutable int local source");
    invalid(locals,[&](Module& x){find_local(x).value=1;},"immutable int local outside binding continuation");

    const auto nested=parse("fnc main():int { const x=20; const y=x+1; return y+y; }");
    invalid(nested,[](Module& x){
        auto& nodes=x.functions.at(static_cast<std::size_t>(x.entry)).nodes;
        auto binding=std::find_if(nodes.begin(),nodes.end(),[](const Node& n){return n.kind==Kind::BindInt;});
        require(binding!=nodes.end(),"missing inner binding");
        // First IntLocal reads outer x inside y's initializer. Referencing
        // y's own initializer is a forward reference, not an initialized read.
        auto read=std::find_if(nodes.begin(),nodes.end(),[](const Node& n){return n.kind==Kind::IntLocal;});
        require(read!=nodes.end(),"missing initializer read");
        read->value=binding->children[0];
    },"invalid immutable int local source");
    std::cout<<"FORGE_IMMUTABLE_LOCAL_IR_PASS mutations=4 boundaries=12\n";

    immutable_local_model::run([](const std::vector<immutable_local_model::Vertex>& tree,
                                  int read,int ref) {
        Module candidate{};
        candidate.entry=0;
        candidate.functions.emplace_back();
        auto& fn=candidate.functions.back();
        fn.name="main";
        for(std::size_t i=0;i<tree.size();++i) {
            const auto& v=tree[i];
            Node node{};
            if(v.left<0) {
                const bool selected=static_cast<int>(i)==read;
                node.kind=selected?Kind::IntLocal:Kind::Constant;
                node.value=selected?ref:1;
            } else {
                node.kind=v.bind?Kind::BindInt:Kind::Add;
                node.children={v.left,v.right};
            }
            fn.nodes.push_back(std::move(node));
        }
        fn.result=static_cast<int>(fn.nodes.size())-1;
        try { verify(candidate); }
        catch(const std::runtime_error& error) {
            const std::string_view reason(error.what());
            require(reason=="invalid immutable int local source" ||
                    reason=="immutable int local outside binding continuation",reason);
            return false;
        }
        return true;
    });

}
