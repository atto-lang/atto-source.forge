#pragma once
// Bounded typed arithmetic recovery, independent SysV x86-64 assembly.
// Source grammar matches the shared closed i64 profile. No imports, recursion,
// general exception effects, ownership, or host calls. Status 1=overflow,
// 2=division by zero. Publish the caller's valid aligned slot only on success.
#include "include/atto/int_division.hpp"
#include <charconv>
#include <cstdint>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
namespace oresforge::typed_recovery_v1 {
class Compiler {
    struct Helper { unsigned id; std::size_t arity; };
    std::ostringstream out;
    std::vector<std::string_view> tokens;
    std::size_t at=0, slots=0;
    std::unordered_map<std::string,Helper> helpers;
    std::unordered_map<std::string,std::size_t> params;
    unsigned count=0, entry=0, serial=0;
    bool has_region=false;
    static constexpr const char* regs[]={"%rdi","%rsi","%rdx","%rcx"};
    static bool digit(char c){return c>='0'&&c<='9';}
    static bool alpha(char c){return (c>='A'&&c<='Z')||(c>='a'&&c<='z')||c=='_';}
    static bool word(char c){return alpha(c)||digit(c);}
    [[noreturn]] void reject(const char* reason) const {
        throw std::runtime_error(std::string("E_TYPED_OVERFLOW_V1: ")+reason+" at token "+std::to_string(at));
    }
    void lex(std::string_view src) {
        if(src.size()>16384)reject("source budget");
        for(std::size_t i=0;i<src.size();) {
            if(src[i]==' '||src[i]=='\n'||src[i]=='\r'||src[i]=='\t'){++i;continue;}
            const auto start=i;
            if(alpha(src[i])){while(i<src.size()&&word(src[i]))++i;}
            else if(digit(src[i])){while(i<src.size()&&digit(src[i]))++i;}
            else if(std::string_view("(){};,:.+-*/").find(src[i])!=std::string_view::npos)++i;
            else reject("unsupported token");
            if(tokens.size()>=4096)reject("token budget");
            tokens.push_back(src.substr(start,i-start));
        }
    }
    std::string_view peek()const{return at<tokens.size()?tokens[at]:std::string_view{};}
    bool eat(std::string_view s){if(peek()!=s)return false;++at;return true;}
    void need(std::string_view s){if(!eat(s))reject("unexpected token");}
    std::string name(){
        const auto s=peek();
        if(s.empty()||!alpha(s.front())||s=="pub"||s=="fnc"||s=="int"||s=="return"||s=="throw"||
           s=="try"||s=="catch"||s=="finally"||s=="if"||s=="else"||s=="fi"||
           s=="is"||s=="type"||s=="ArithmeticOverflowError"||s=="Error"||
           s=="true"||s=="false"||s=="main")reject("invalid name");
        ++at;return std::string(s);
    }
    std::int64_t literal(bool negative){
        const auto t=peek();if(t.empty()||!digit(t.front()))reject("expected literal");
        std::string s=negative?"-":"";s+=t;
        std::int64_t result=0;
        auto parsed=std::from_chars(s.data(),s.data()+s.size(),result);
        if(parsed.ec!=std::errc{}||parsed.ptr!=s.data()+s.size())reject("literal range");
        ++at;return result;
    }

    std::string label(std::string_view suffix) const {
        return ".Lrecover_"+std::to_string(count)+"_"+std::string(suffix);
    }
    void push(){out<<"  pushq %rax\n";++slots;}
    void pop(const char* reg){if(!slots)reject("internal stack accounting");out<<"  popq "<<reg<<"\n";--slots;}
    void number(std::int64_t value){out<<"  movabsq $"<<value<<", %rax\n";}
    void arithmetic(char op){
        pop("%rcx"); // lhs; rhs in rax
        if(op=='/'){
            const auto ok=label("div_"+std::to_string(++serial));
            out<<"  testq %rax, %rax\n  jz "<<label("zero")<<"\n"
               <<"  cmpq $-1, %rax\n  jne "<<ok<<"\n"
               <<"  movabsq $-9223372036854775808, %r10\n  cmpq %r10, %rcx\n  je "<<label("overflow")<<"\n"
               <<ok<<":\n  movq %rax, %r10\n  movq %rcx, %rax\n  cqto\n  idivq %r10\n";
        }else{
            if(op=='+')out<<"  addq %rcx, %rax\n";
            else if(op=='-')out<<"  subq %rax, %rcx\n  movq %rcx, %rax\n";
            else out<<"  imulq %rcx, %rax\n";
            out<<"  jo "<<label("overflow")<<"\n";
        }
    }
    void primary(unsigned depth){
        if(depth>32)reject("expression depth");
        if(eat("-")){
            if(!peek().empty()&&digit(peek().front())){number(literal(true));return;}
            number(0);push();primary(depth+1);arithmetic('-');return;
        }
        if(eat("(")){expr(depth+1);need(")");return;}
        if(!peek().empty()&&digit(peek().front())){number(literal(false));return;}
        auto n=name();
        if(n=="Integer"&&eat(".")){
            if(params.count(n)||helpers.count(n))reject("Integer is shadowed");
            need("div_trunc");need("(");expr(depth+1);need(",");push();expr(depth+1);need(")");
            arithmetic('/');return;
        }
        if(eat("(")){
            if(params.count(n))reject("call shadowed by parameter");
            auto it=helpers.find(n);if(it==helpers.end())reject("unknown/forward/recursive callee");
            std::size_t argc=0;
            if(!eat(")")){
                do{if(argc==4)reject("argument budget");expr(depth+1);push();++argc;}while(eat(","));
                need(")");
            }
            if(argc!=it->second.arity)reject("call arity");
            while(argc){--argc;pop(regs[argc]);}
            const bool pad=slots%2!=0;
            if(pad)out<<"  subq $8, %rsp\n";
            out<<"  call .Lrecover_fn_"<<it->second.id<<"\n";
            if(pad)out<<"  addq $8, %rsp\n";
            out<<"  testl %edx, %edx\n  jnz "<<label("failure")<<"\n";
            return;
        }
        auto it=params.find(n);if(it==params.end())reject("unbound scalar");
        out<<"  movq -"<<8*(it->second+1)<<"(%rbp), %rax\n";
    }
    void product(unsigned depth){
        primary(depth);
        for(;;){
            if(peek()=="/")
                throw std::runtime_error(std::string(atto::forge::int_division_error)+" at token "+std::to_string(at));
            if(!eat("*"))return;
            push();primary(depth);arithmetic('*');
        }
    }
    void expr(unsigned depth=0){
        product(depth);
        while(peek()=="+"||peek()=="-"){const char op=peek().front();++at;push();product(depth);arithmetic(op);}
    }
    void function(){
        if(entry||++count>16)reject("entry must be last; function budget");
        const bool pub=eat("pub");need("fnc");
        const bool main=eat("main");auto n=main?std::string("main"):name();
        if(pub!=main||helpers.count(n))reject("visibility or duplicate");
        need("(");std::vector<std::string> names;
        if(!eat(")")){
            do{
                if(names.size()>=4)reject("parameter budget");
                std::string param;
                if(eat("int"))param=name();else{param=name();need(":");need("int");}
                for(const auto& old:names)if(old==param)reject("duplicate parameter");
                names.push_back(param);
            }while(eat(","));need(")");
        }
        need(":");need("int");need("{");
        params.clear();slots=0;
        out<<".Lrecover_fn_"<<count<<":\n  pushq %rbp\n  movq %rsp, %rbp\n  subq $32, %rsp\n";
        for(std::size_t i=0;i<names.size();++i){params.emplace(names[i],i);out<<"  movq "<<regs[i]<<", -"<<8*(i+1)<<"(%rbp)\n";}
        const bool caught=eat("try");if(caught)need("{");
        need("return");expr();need(";");
        if(slots!=0)reject("internal stack accounting");
        std::int64_t fallback=0;
        if(caught){
            has_region=true;
            need("}");need("catch");need("(");auto binding=name();need(")");
            if(params.count(binding))reject("catch shadow");
            need("{");need("if");need(binding);need("is");need("type");need("ArithmeticOverflowError");
            need("{");need("return");const bool neg=eat("-");fallback=literal(neg);need(";");need("}");
            need("else");need("{");need("throw");need(binding);need(";");need("}");eat("fi");
            need("}");need("finally");need("{");need("}");
        }
        need("}");
        out<<"  xorl %edx, %edx\n  leave\n  ret\n"
           <<label("overflow")<<":\n  movl $1, %edx\n  jmp "<<label("failure")<<"\n"
           <<label("zero")<<":\n  movl $2, %edx\n"<<label("failure")<<":\n";
        if(caught){
            out<<"  cmpl $1, %edx\n  jne "<<label("propagate")<<"\n";
            number(fallback);
            out<<"  xorl %edx, %edx\n  leave\n  ret\n"<<label("propagate")<<":\n";
        }
        out<<"  xorl %eax, %eax\n  leave\n  ret\n";
        if(main)entry=count;else helpers.emplace(std::move(n),Helper{count,names.size()});
    }
public:
    explicit Compiler(std::string_view source){lex(source);}
    std::string compile(){
        out<<".text\n";
        while(at<tokens.size())function();
        if(!entry||!has_region)reject("missing entry or typed region");
        out<<".globl oreslang_scalar_entry\n.type oreslang_scalar_entry,@function\noreslang_scalar_entry:\n"
           <<"  pushq %rbp\n  movq %rsp, %rbp\n  subq $16, %rsp\n  movq %r8, -8(%rbp)\n"
           <<"  call .Lrecover_fn_"<<entry<<"\n  testl %edx, %edx\n  jne .Lrecover_return\n"
           <<"  movq -8(%rbp), %rcx\n  movq %rax, (%rcx)\n.Lrecover_return:\n"
           <<"  movl %edx, %eax\n  leave\n  ret\n.size oreslang_scalar_entry,.-oreslang_scalar_entry\n.section .note.GNU-stack,\"\",@progbits\n";
        return out.str();
    }
};
inline std::string compile(std::string_view source){return Compiler(source).compile();}
} // namespace oresforge::typed_recovery_v1
