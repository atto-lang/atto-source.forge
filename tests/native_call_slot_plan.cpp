#include "compiler/call_native.hpp"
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
}
