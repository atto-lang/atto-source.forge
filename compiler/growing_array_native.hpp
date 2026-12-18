#pragma once
// Closed growable scalar Array source profile. Real SysV x86-64 assembly.
// No general collection ABI, actor arena, or physical erasure guarantee.
#include "compiler/source_utf8.hpp"
#include "codegen/native.hpp"
#include <charconv>
#include <cstdint>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace oresforge::growing_array_native {
class Parser {
  struct Index { bool dynamic; std::int64_t value; };
  enum class Kind { Add, Get, Set, Size };
  struct Op { Kind kind; Index index; std::int64_t value; };
  std::vector<std::string> tokens_;
  std::size_t at_=0;
  std::int64_t selected_=0;
  std::vector<Op> ops_;
  [[noreturn]] static void bad(){throw std::runtime_error("E_UNSUPPORTED: bounded scalar sequence source profile");}
  static bool letter(unsigned char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z');}
  static bool digit(unsigned char c){return c>='0'&&c<='9';}
  static bool space(unsigned char c){return c==' '||c=='\t'||c=='\r'||c=='\n';}
  std::string_view peek()const{return at_<tokens_.size()?std::string_view(tokens_[at_]):std::string_view{};}
  bool eat(std::string_view t){if(peek()!=t)return false;++at_;return true;}
  void need(std::string_view t){if(!eat(t))bad();}
  std::string pop(){if(at_>=tokens_.size())bad();return tokens_[at_++];}
  std::string name(){
    auto n=pop();
    if(n.empty()||n.size()>64||!letter(n.front()))bad();
    for(unsigned char c:n)if(!letter(c)&&!digit(c)&&c!='_')bad();
    // Narrow first profile: only unambiguous local identities admitted.
    // Do not accept arbitrary identifiers before full language name resolution.
    if(n!="selector"&&n!="index"&&n!="slots"&&n!="pair"&&n!="v"&&n!="chosen")bad();
    return n;
  }
  std::int64_t number(){
    const bool negative=eat("-");
    auto n=pop();
    if(n.empty()||n.size()>19)bad();
    for(unsigned char c:n)if(!digit(c))bad();
    if(negative)n.insert(n.begin(),'-');
    std::int64_t v=0;
    const auto r=std::from_chars(n.data(),n.data()+n.size(),v);
    if(r.ec!=std::errc{}||r.ptr!=n.data()+n.size())bad();
    return v;
  }
  void parse(){
    need("fnc");auto selector=name();need("(");need(")");need(":");need("int");
    need("{");need("return");selected_=number();need(";");need("}");
    need("pub");need("fnc");need("main");need("(");need(")");need(":");need("void");need("{");
    need("let");need("mut");need("Array");need("<");need("int");need(">");
    auto root=name();if(root==selector)bad();need("=");need("new");need("Array");need("<");need("int");need(">");need("(");need(")");need(";");
    need("val");need("int");auto binding=name();if(binding==root||binding==selector)bad();
    need("=");need(selector);need("(");need(")");need(";");
    while(!eat("return")){
      if(ops_.size()==32)bad();
      const bool print=eat("stdio");
      if(print){need(".");need("println");need("(");}
      need(root);need(".");
      if(print&&eat("size"))ops_.push_back({Kind::Size,{false,0},0});
      else if(!print&&eat("add")){need("(");auto v=number();need(")");ops_.push_back({Kind::Add,{false,0},v});}
      else{
        need(print?"get":"set");need("(");Index i{true,0};if(!eat(binding))i={false,number()};
        std::int64_t v=0;if(!print){need(",");v=number();}
        need(")");ops_.push_back({print?Kind::Get:Kind::Set,i,v});
      }
      if(print)need(")");
      need(";");
    }
    need(";");need("}");if(at_!=tokens_.size()||ops_.empty())bad();
  }
  explicit Parser(std::string_view s){
    if(s.size()>65536)bad();
    oresforge::source::validate_utf8(s);
    for(unsigned char c:s)if(c>=127||(c<32&&!space(c)))bad();
    for(std::size_t i=0;i<s.size();){
      auto c=static_cast<unsigned char>(s[i]);
      if(space(c)){++i;continue;}
      if(s.substr(i,2)=="//"){i+=2;while(i<s.size()&&s[i]!='\n'&&s[i]!='\r')++i;continue;}
      auto start=i++;
      if(letter(c)){while(i<s.size()&&(letter(s[i])||digit(s[i])||s[i]=='_'))++i;}
      else if(digit(c)){while(i<s.size()&&digit(s[i]))++i;}
      else if(std::string_view("{}():;,.=+-<>[]").find(c)==std::string_view::npos)bad();
      tokens_.emplace_back(s.substr(start,i-start));if(tokens_.size()>1024)bad();
    }
    parse();
  }
  std::string emit(bool host)const{
    std::ostringstream out;
    // Stack-local 31 cells at -304..-64, metadata at -8..-48.
    // All calls use aligned SysV stack. No host allocator or host Array oracle.
    out<<R"ASM(.section .rodata
.Lgrow_fmt:
  .asciz "%lld\n"
.text
)ASM";
    const auto symbol=host?"atto_growing_array_host_run":"atto_growing_array_run";
    out<<".globl "<<symbol<<"\n";
    if(!host)out<<".hidden "<<symbol<<"\n";
    out<<".type "<<symbol<<",@function\n"<<symbol<<":\n";
    out<<R"ASM(  pushq %rbp
  movq %rsp,%rbp
)ASM";
    if(host)out<<R"ASM(  subq $64,%rsp
  testq %rdx,%rdx
  jz .Lgrow_bad_budget
  testq $7,%rdx
  jnz .Lgrow_bad_budget
  cmpq $248,%rcx
  jne .Lgrow_bad_budget
  movq %rdx,-56(%rbp)
)ASM";
    else out<<"  subq $304,%rsp\n  leaq -304(%rbp),%rdx\n  movq %rdx,-56(%rbp)\n";
    out<<R"ASM(  movq %rdi,-8(%rbp)
  movslq %esi,%rax
  movq %rax,-16(%rbp)
  cmpq $8,%rax
  jl .Lgrow_bad_budget
  cmpq $248,%rax
  jg .Lgrow_bad_budget
  movq -56(%rbp),%rdi
  xorl %eax,%eax
  movl $31,%ecx
  rep stosq
  movq $0,-24(%rbp)
  movq $1,-32(%rbp)
  movq $0,-40(%rbp)
  movq $1,-48(%rbp)
)ASM";
    for(std::size_t k=0;k<ops_.size();++k){
      const auto& op=ops_[k];const auto tag=std::to_string(k);
      if(op.kind==Kind::Add){
        out<<"  movq -24(%rbp),%rax\n  cmpq -32(%rbp),%rax\n  jne .Lappend_"<<tag<<"\n"
           <<R"ASM(  movq -32(%rbp),%r10
  cmpq $16,%r10
  je .Lgrow_denied
  movq -48(%rbp),%r9
  leaq (%r9,%r10,2),%rax
  cmpq $31,%rax
  ja .Lgrow_denied
  leaq (,%rax,8),%rdx
  cmpq -16(%rbp),%rdx
  ja .Lgrow_denied
  movq -40(%rbp),%r8
  movq -56(%rbp),%r11
  xorq %rcx,%rcx
)ASM"
           <<".Lcopy_"<<tag<<":\n  leaq (%r8,%rcx),%rax\n  movq (%r11,%rax,8),%rdx\n  movq $0,(%r11,%rax,8)\n  leaq (%r9,%rcx),%rax\n  movq %rdx,(%r11,%rax,8)\n  incq %rcx\n  cmpq %r10,%rcx\n  jb .Lcopy_"<<tag<<"\n"
           <<"  movq %r9,-40(%rbp)\n  addq %r10,%r10\n  movq %r10,-32(%rbp)\n  addq %r10,%r9\n  movq %r9,-48(%rbp)\n.Lappend_"<<tag<<":\n"
           <<"  movq -40(%rbp),%rax\n  addq -24(%rbp),%rax\n  movabsq $"<<op.value<<",%rdx\n  movq -56(%rbp),%r11\n  movq %rdx,(%r11,%rax,8)\n  incq -24(%rbp)\n";
      }else if(op.kind==Kind::Size){
        out<<"  movq -24(%rbp),%rsi\n  leaq .Lgrow_fmt(%rip),%rdi\n  xorl %eax,%eax\n  call printf@PLT\n";
      }else{
        if(op.index.dynamic)out<<"  movq -8(%rbp),%rax\n";else out<<"  movabsq $"<<op.index.value<<",%rax\n";
        out<<"  testq %rax,%rax\n  js .Lgrow_index\n  cmpq -24(%rbp),%rax\n  jge .Lgrow_index\n  addq -40(%rbp),%rax\n";
        if(op.kind==Kind::Set)out<<"  movabsq $"<<op.value<<",%rdx\n  movq -56(%rbp),%r11\n  movq %rdx,(%r11,%rax,8)\n";
        else out<<"  movq -56(%rbp),%r11\n  movq (%r11,%rax,8),%rsi\n  leaq .Lgrow_fmt(%rip),%rdi\n  xorl %eax,%eax\n  call printf@PLT\n";
      }
    }
    out<<R"ASM(  xorl %edx,%edx
  jmp .Lgrow_clear
.Lgrow_index:
  movl $10,%edx
  jmp .Lgrow_clear
.Lgrow_denied:
  movl $12,%edx
.Lgrow_clear:
  movq -56(%rbp),%rdi
  xorl %eax,%eax
  movl $31,%ecx
  rep stosq
  movl %edx,%eax
  leave
  ret
.Lgrow_bad_budget:
  movl $12,%eax
  leave
  ret
)ASM";
    out<<".size "<<symbol<<", .-"<<symbol<<"\n";
    if(host){out<<".section .note.GNU-stack,\"\",@progbits\n";return out.str();}
    out<<R"ASM(.globl main
.type main,@function
main:
  subq $8,%rsp
)ASM"
       <<"  movabsq $"<<selected_<<",%rdi\n  movl $248,%esi\n  call atto_growing_array_run\n  addq $8,%rsp\n  ret\n.size main, .-main\n.section .note.GNU-stack,\"\",@progbits\n";
    return out.str();
  }
public:
  static std::string compile(std::string_view s,Arch arch,bool host=false){
    if(arch!=Arch::X86_64)bad();
    return Parser(s).emit(host);
  }
};
}
