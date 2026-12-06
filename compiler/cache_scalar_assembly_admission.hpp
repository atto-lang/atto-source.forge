#pragma once
#include <charconv>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace oresforge::cache {
// Admission policy for the cache-specific x86-64 runtime frame. This is
// deliberately separate from audit_scalar_assembly: the ordinary public
// scalar leaf ABI continues to forbid stack spills. The cache emitter spills
// every incoming parameter into sequential private slots before evaluating
// the SSA graph. Only initialized slots may be read, and the return slot is
// reserved but never written.
inline void audit_cache_scalar_assembly(std::string_view input) {
    auto deny=[](){throw std::runtime_error("E_ASM_ADMISSION: cache scalar frame");};
    if(input.empty()||input.size()>4*1024*1024||input.back()!='\n')deny();
    std::vector<std::string_view> lines;
    while(!input.empty()){
        auto end=input.find('\n');
        if(end==std::string_view::npos||end>128||lines.size()>=16400)deny();
        lines.push_back(input.substr(0,end));input.remove_prefix(end+1);
    }
    std::size_t pos=0,slots=0,parameters=0;
    auto next=[&](){if(pos>=lines.size())deny();return lines[pos++];};
    auto exact=[&](std::string_view want){if(next()!=want)deny();};
    auto integer=[&](std::string_view v){
        std::int64_t n=0;
        auto r=std::from_chars(v.data(),v.data()+v.size(),n);
        if(v.empty()||r.ec!=std::errc{}||r.ptr!=v.data()+v.size()||std::to_string(n)!=v)deny();
        return n;
    };
    auto middle=[&](std::string_view line,std::string_view pre,std::string_view post){
        if(!line.starts_with(pre)||!line.ends_with(post)||line.size()<pre.size()+post.size())deny();
        return line.substr(pre.size(),line.size()-pre.size()-post.size());
    };
    auto offset=[&](std::string_view operand){
        constexpr std::string_view suffix="(%rsp)";
        if(!operand.ends_with(suffix))deny();
        auto n=integer(operand.substr(0,operand.size()-suffix.size()));
        if(n<0||n%8||n>32760)deny();
        return static_cast<std::size_t>(n);
    };
    auto store=[&](std::string_view line){
        auto n=offset(middle(line,"  movq %rax, ",""));
        if(n!=slots*8)deny();
        ++slots;
    };
    auto load=[&](std::string_view line){
        auto n=offset(middle(line,"  movq "," , %rax"));
        if(n>=slots*8)deny();
        return n;
    };
    exact(".text");exact(".globl oresforge_entry");
    exact(".type oresforge_entry, @function");exact("oresforge_entry:");
    auto frame=integer(middle(next(),"  subq $",", %rsp"));
    if(frame<16||frame>32768||frame%16)deny();
    constexpr const char* params[]={"%rdi","%rsi","%rdx","%rcx"};
    bool parameters_closed=false,returned=false;
    while(pos<lines.size()){
        auto line=next();
        bool parameter=false;
        if(parameters<4){
            std::string prefix=std::string("  movq ")+params[parameters]+", ";
            if(line.starts_with(prefix)){
                if(parameters_closed||offset(line.substr(prefix.size()))!=slots*8)deny();
                ++parameters;++slots;parameter=true;
            }
        }
        if(parameter)continue;
        parameters_closed=true;
        if(line.starts_with("  movabs $")){
            (void)integer(middle(line,"  movabs $",", %rax"));
            store(next());
            continue;
        }
        // A non-constant instruction begins with a read of an initialized
        // slot into RAX. Its next instruction is either a checked arithmetic
        // operation or the unique return epilogue.
        auto source=offset(middle(line,"  movq "," , %rax"));
        if(source>=slots*8)deny();
        auto op=next();
        if(op.starts_with("  addq $")&&op.ends_with(", %rsp")){
            if(integer(middle(op,"  addq $",", %rsp"))!=frame)deny();
            auto expected=((slots+1)*8+15)/16*16;
            if(expected!=static_cast<std::size_t>(frame))deny();
            exact("  ret");returned=true;break;
        }
        std::string_view pre;
        if(op.starts_with("  addq "))pre="  addq ";
        else if(op.starts_with("  subq "))pre="  subq ";
        else if(op.starts_with("  imulq "))pre="  imulq ";
        else deny();
        auto rhs=offset(middle(op,pre,", %rax"));
        if(rhs>=slots*8)deny();
        exact("  jo .Loresforge_overflow");
        store(next());
    }
    if(!returned)deny();
    exact(".Loresforge_overflow:");exact("  ud2");
    exact(".size oresforge_entry, .-oresforge_entry");
    exact(".section .note.GNU-stack,\"\",@progbits");
    if(pos!=lines.size())deny();
}
} // namespace oresforge::cache
