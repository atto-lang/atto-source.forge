#include "compiler/cache_scalar_assembly_admission.hpp"
#include "compiler/scalar_assembly_admission.hpp"
#include <iostream>
#include <stdexcept>
#include <string>

static void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
static void reject(const std::string& text,const char* why){
    try{oresforge::cache::audit_cache_scalar_assembly(text);}
    catch(const std::runtime_error&){return;}
    throw std::runtime_error(why);
}
int main(){
    const std::string valid=
        ".text\n.globl oresforge_entry\n.type oresforge_entry, @function\noresforge_entry:\n"
        "  subq $48, %rsp\n"
        "  movq %rdi, 0(%rsp)\n"
        "  movq %rsi, 8(%rsp)\n"
        "  movabs $2, %rax\n"
        "  movq %rax, 16(%rsp)\n"
        "  movq 0(%rsp), %rax\n"
        "  imulq 8(%rsp), %rax\n"
        "  jo .Loresforge_overflow\n"
        "  movq %rax, 24(%rsp)\n"
        "  movq 24(%rsp), %rax\n"
        "  addq 16(%rsp), %rax\n"
        "  jo .Loresforge_overflow\n"
        "  movq %rax, 32(%rsp)\n"
        "  movq 32(%rsp), %rax\n"
        "  addq $48, %rsp\n"
        "  ret\n"
        ".Loresforge_overflow:\n  ud2\n"
        ".size oresforge_entry, .-oresforge_entry\n"
        ".section .note.GNU-stack,\"\",@progbits\n";
    oresforge::cache::audit_cache_scalar_assembly(valid);
    bool strictDenied=false;
    try{oresforge::cache::audit_scalar_assembly(valid);}catch(const std::runtime_error&){strictDenied=true;}
    require(strictDenied,"ordinary no-spill leaf policy must remain strict");
    auto bad=valid;
    auto replace=[&](std::string from,std::string to){
        auto p=bad.find(from);require(p!=std::string::npos,"mutation anchor");bad.replace(p,from.size(),to);
    };
    bad=valid;replace("  subq $48, %rsp","  subq $32, %rsp");reject(bad,"wrong frame size admitted");
    bad=valid;replace("  movq %rsi, 8(%rsp)","  movq %rdi, 8(%rsp)");reject(bad,"wrong incoming ABI register admitted");
    bad=valid;replace("  movq 0(%rsp), %rax","  movq 40(%rsp), %rax");reject(bad,"uninitialized return slot read admitted");
    bad=valid;replace("  movq %rax, 24(%rsp)","  movq %rax, 40(%rsp)");reject(bad,"skipped SSA slot admitted");
    bad=valid;replace("  jo .Loresforge_overflow\n","");reject(bad,"unchecked arithmetic admitted");
    bad=valid;replace("  addq $48, %rsp","  addq $16, %rsp");reject(bad,"wrong stack restoration admitted");
    bad=valid;replace("  movq %rdi, 0(%rsp)","  movq %r8, 0(%rsp)");reject(bad,"non-ABI register spill admitted");
    bad=valid+"  nop\n";reject(bad,"trailing instruction admitted");
    std::cout<<"FORGE_CACHE_SCALAR_ASSEMBLY_ADMISSION|valid=1|mutations=8|ordinary_leaf_still_strict\n";
}
