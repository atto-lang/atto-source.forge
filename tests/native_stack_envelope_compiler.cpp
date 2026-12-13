#include "compiler/call_native_stack_envelope.hpp"
#include <iostream>
#include <stdexcept>
using namespace oresforge::calls;
namespace {
void require(bool ok) { if (!ok) throw std::runtime_error("compiler stack envelope mismatch"); }
}
int main() {
    const auto leaf = parse("fnc main():int{return 42;}");
    require(native_stack_envelope(leaf) == 128);
    require(interpret(leaf,{}) == 42);
    const auto fit = require_native_stack_budget(leaf, 256, 128);
    require(fit.status == stack_budget::Status::fits && fit.envelope_bytes == 128 &&
            fit.remaining_bytes == 128);
    unsigned budget_denials=0;
    for (const auto budget : {127u,255u}) {
        try { (void)require_native_stack_budget(leaf,budget,128); }
        catch (const std::runtime_error&) { ++budget_denials; }
    }
    require(budget_denials == 2);

    const auto pair = parse("fnc f():int{return 42;} fnc main():int{return f();}");
    require(native_stack_envelope(pair) == 224);
    require(interpret(pair,{}) == 42);
    const auto wide = parse("fnc f(int a,int b,int c,int d,int e,int f,int g,int h):int{return a;} fnc main():int{return f(42,0,0,0,0,0,0,0);}");
    require(native_stack_envelope(wide) == 320);
    require(interpret(wide,{}) == 42);
    const auto wide16 = parse("fnc f(int p0,int p1,int p2,int p3,int p4,int p5,int p6,int p7,int p8,int p9,int p10,int p11,int p12,int p13,int p14,int p15):int{return p8+p15;} fnc main():int{return f(1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16);}");
    require(interpret(wide16,{}) == 25);
    const auto asm16 = emit_asm(wide16,oresforge::Arch::X86_64);
    require(asm16.find("movq %r8, -136(%rbp)") != std::string::npos);
    require(asm16.find("subq $96, %rsp") != std::string::npos);
    require(native_stack_envelope(wide16) > native_stack_envelope(wide));
    const auto recursive = parse("fnc f(int n):int{if n eq 0 then return 42; fi return f(n-1);} fnc main():int{return f(2);}");
    const auto peak = native_stack_envelope(recursive);
    require(peak > native_stack_envelope(pair) && peak <= 278568);
    require(interpret(recursive,{}) == 42);
    require(!emit_asm(recursive,oresforge::Arch::X86_64).empty());
    const auto unrelated = parse("fnc f(int n):int{if n eq 0 then return 42; fi return f(n-1);} fnc main():int{return 42;}");
    require(native_stack_envelope(unrelated) == native_stack_envelope(leaf));
    // Composition regression: new scalar operations use existing value slots,
    // and do not introduce a native call edge for Integer.rem.
    const auto local_rem = parse("fnc main():int{const int x=44; return Integer.rem(x,3);}");
    const auto frame = [](std::size_t nodes) {
        return 16u + ((8u * (9u + nodes) + 15u) / 16u) * 16u;
    };
    require(interpret(local_rem,{}) == 2);
    require(native_stack_envelope(local_rem) == 32u + frame(local_rem.functions.at(local_rem.entry).nodes.size()));
    require(!emit_asm(local_rem,oresforge::Arch::X86_64).empty());
    const auto local_call_rem = parse("fnc leaf():int{return 44;} fnc main():int{const int x=leaf(); return Integer.rem(x,3);}");
    require(interpret(local_call_rem,{}) == 2);
    require(local_call_rem.functions.size() == 2);
    require(native_stack_envelope(local_call_rem) == 32u + frame(local_call_rem.functions.at(local_call_rem.entry).nodes.size()) +
            frame(local_call_rem.functions.at(local_call_rem.entry == 0 ? 1 : 0).nodes.size()));
    require(!emit_asm(local_call_rem,oresforge::Arch::X86_64).empty());
    bool denied = false;
    try { (void)native_stack_envelope(Module{}); }
    catch (const std::runtime_error&) { denied = true; }
    require(denied);
    std::cout << "FRAME_ENVELOPE_COMPILER_PASS leaf=128 pair=224 wide=320 recursive=" << peak
              << " unreachable=excluded invalid=denied\n";
}
