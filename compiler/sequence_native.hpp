#pragma once
// Closed scalar sequence source profile. Real SysV x86-64 assembly, no
// interpreter, aggregate identity/escape, heap, or general collection ABI.
#include "compiler/source_utf8.hpp"
#include "codegen/native.hpp"
#include <charconv>
#include <cstdint>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace oresforge::sequence_native {
class Parser {
  struct Index { bool dynamic; std::int64_t value; };
  enum class Sort { None, Asc, Desc };
  struct Op { Index index; bool write; std::int64_t value; Sort sort=Sort::None; };
  std::vector<std::string> tokens_;
  std::size_t at_=0;
  std::int64_t selected_=0;
  std::vector<std::int64_t> cells_;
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
    if(n!="selector"&&n!="index"&&n!="slots"&&n!="pair")bad();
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
  Index index(const std::string& binding){
    need("[");Index i{true,0};
    if(!eat(binding))i={false,number()};
    need("]");return i;
  }
  void parse(){
    need("fnc");auto selector=name();need("(");need(")");need(":");need("int");
    need("{");need("return");selected_=number();need(";");need("}");
    need("pub");need("fnc");need("main");need("(");need(")");need(":");need("void");need("{");
    const bool array=eat("val");
    if(array){need("Array");need("<");need("int");need(">");}
    else need("const");
    auto root=name();if(root==selector)bad();need("=");
    if(array)need("[");else{need("tuple");need("(");}
    for(;;){
      if(cells_.size()==16)bad();
      cells_.push_back(number());
      if(eat(array?"]":")"))break;
      need(",");
    }
    need(";");need("val");need("int");auto binding=name();
    if(binding==root||binding==selector)bad();
    need("=");need(selector);need("(");need(")");need(";");
    while(!eat("return")){
      if(ops_.size()==32)bad();
      if(eat("stdio")){
        need(".");need("println");need("(");need(root);
        auto i=index(binding);need(")");need(";");ops_.push_back({i,false,0});
      }else if(array&&eat("Integer")){
        need(".");need("sort");need("(");need(root);need(")");need(";");ops_.push_back({{false,0},false,0,Sort::Asc});
      }else if(array&&eat(root)){
        if(eat(".")){
          const auto sort=eat("sort")?Sort::Asc:eat("sort_desc")?Sort::Desc:Sort::None;
          if(sort==Sort::None)bad();
          need("(");need(")");need(";");ops_.push_back({{false,0},false,0,sort});
        }else{
          auto i=index(binding);need("=");auto v=number();need(";");ops_.push_back({i,true,v});
        }
      }else bad();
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
  std::string emit(bool heap32)const{
    std::ostringstream out;
    const auto frame=heap32?16:((cells_.size()+1)*8+15)/16*16;
    out<<".section .rodata\n.Lseq_fmt:\n  .asciz \"%lld\\n\"\n.text\n"
       <<".Lseq_selector:\n  movabsq $"<<selected_<<", %rax\n  ret\n"
       <<".globl atto_sequence_run\n.hidden atto_sequence_run\n.type atto_sequence_run,@function\natto_sequence_run:\n"
       <<"  pushq %rbp\n  movq %rsp, %rbp\n  subq $"<<frame<<", %rsp\n  movq %rdi, -8(%rbp)\n";
    if(heap32)out<<"  movq $"<<cells_.size()*8<<", %rdi\n  call atto_sequence_heap32_acquire@PLT\n  testq %rax, %rax\n  je .Lseq_heap_denied\n  movq %rax, -16(%rbp)\n";
    for(std::size_t i=0;i<cells_.size();++i){
      out<<"  movabsq $"<<cells_[i]<<", %rax\n";
      if(heap32)out<<"  movq -16(%rbp), %rdx\n  movq %rax, "<<i*8<<"(%rdx)\n";
      else out<<"  movq %rax, -"<<(i+2)*8<<"(%rbp)\n";
    }
    for(std::size_t k=0;k<ops_.size();++k){
      const auto& op=ops_[k];
      if(op.sort!=Sort::None){
        // Compare adjacent signed i64 cells, without calls or subtraction.
        // Heap32 uses the live lent span; never address stack cells in this mode.
        // r8 is caller-saved and no call occurs in the compare-exchange loop.
        if(heap32)out<<"  movq -16(%rbp), %r8\n";
        for(std::size_t pass=1;pass<cells_.size();++pass){
          for(std::size_t j=0;j<cells_.size()-pass;++j){
            const auto address=[heap32](std::size_t i){
              return heap32?std::to_string(i*8)+"(%r8)":"-"+std::to_string((i+2)*8)+"(%rbp)";
            };
            const auto left=address(j),right=address(j+1);
            const auto label=".Lseq_sort_"+std::to_string(k)+"_"+std::to_string(pass)+"_"+std::to_string(j);
            out<<"  movq "<<left<<", %rax\n  movq "<<right<<", %rdx\n  cmpq %rdx, %rax\n"
               <<(op.sort==Sort::Asc?"  jle ":"  jge ")<<label<<"\n"
               <<"  movq %rdx, "<<left<<"\n  movq %rax, "<<right<<"\n"<<label<<":\n";
          }
        }
        continue;
      }
      if(op.index.dynamic)out<<"  movq -8(%rbp), %rax\n";
      else out<<"  movabsq $"<<op.index.value<<", %rax\n";
      out<<"  cmpq $0, %rax\n  jl .Lseq_denied\n  cmpq $"<<cells_.size()<<", %rax\n  jge .Lseq_denied\n";
      for(std::size_t i=0;i<cells_.size();++i)out<<"  cmpq $"<<i<<", %rax\n  je .Lseq_"<<k<<"_"<<i<<"\n";
      out<<"  jmp .Lseq_denied\n";
      for(std::size_t i=0;i<cells_.size();++i){
        out<<".Lseq_"<<k<<"_"<<i<<":\n";
        if(heap32)out<<"  movq -16(%rbp), %rdx\n";
        if(op.write){
          out<<"  movabsq $"<<op.value<<", %rax\n";
          if(heap32)out<<"  movq %rax, "<<i*8<<"(%rdx)\n";
          else out<<"  movq %rax, -"<<(i+2)*8<<"(%rbp)\n";
        }else{
          if(heap32)out<<"  movq "<<i*8<<"(%rdx), %rsi\n";
          else out<<"  movq -"<<(i+2)*8<<"(%rbp), %rsi\n";
          out<<"  leaq .Lseq_fmt(%rip), %rdi\n  xorl %eax, %eax\n  call printf@PLT\n";
        }
        out<<"  jmp .Lseq_next_"<<k<<"\n";
      }
      out<<".Lseq_next_"<<k<<":\n";
    }
    if(heap32)out<<"  movq -16(%rbp), %rdi\n  call atto_sequence_heap32_release@PLT\n";
    out<<"  xorl %eax, %eax\n  leave\n  ret\n.Lseq_denied:\n";
    if(heap32)out<<"  movq -16(%rbp), %rdi\n  call atto_sequence_heap32_release@PLT\n";
    out<<"  movl $10, %eax\n  leave\n  ret\n";
    if(heap32)out<<".Lseq_heap_denied:\n  movl $12, %eax\n  leave\n  ret\n";
    out<<".size atto_sequence_run, .-atto_sequence_run\n.globl main\n.type main,@function\nmain:\n"
       <<"  subq $8, %rsp\n  call .Lseq_selector\n  movq %rax, %rdi\n  call atto_sequence_run\n  addq $8, %rsp\n  ret\n"
       <<".size main, .-main\n.section .note.GNU-stack,\"\",@progbits\n";
    return out.str();
  }
public:
  static std::string compile(std::string_view s,Arch arch,bool heap32=false){
    if(arch!=Arch::X86_64)bad();
    return Parser(s).emit(heap32);
  }
};
}
