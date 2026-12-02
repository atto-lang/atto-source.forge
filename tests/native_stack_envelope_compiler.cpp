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
    const auto recursive = parse("fnc f(int n):int{if n eq 0 then return 42; fi return f(n-1);} fnc main():int{return f(2);}");
    const auto peak = native_stack_envelope(recursive);
    require(peak > native_stack_envelope(pair) && peak <= 278568);
    require(interpret(recursive,{}) == 42);
    require(!emit_asm(recursive,oresforge::Arch::X86_64).empty());
    const auto unrelated = parse("fnc f(int n):int{if n eq 0 then return 42; fi return f(n-1);} fnc main():int{return 42;}");
    require(native_stack_envelope(unrelated) == native_stack_envelope(leaf));
    bool denied = false;
    try { (void)native_stack_envelope(Module{}); }
    catch (const std::runtime_error&) { denied = true; }
    require(denied);
    std::cout << "FRAME_ENVELOPE_COMPILER_PASS leaf=128 pair=224 wide=320 recursive=" << peak
              << " unreachable=excluded invalid=denied\n";
}
