#pragma once
// Closed readonly class source -> real native pointer ABI. No externally
// constructible proof, actor capability, escaping reference or heap runtime.
#include "compiler/source_utf8.hpp"
#include "codegen/native.hpp"
#include <algorithm>
#include <charconv>
#include <cstdint>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include <utility>

namespace oresforge::readonly_native {
inline constexpr std::string_view marker="// atto-ownership: borrow-default-v1";
inline bool selected(std::string_view s) {
  auto first=s.substr(0,s.find('\n'));
  if (!first.empty() && first.back()=='\r') first.remove_suffix(1);
  return first==marker;
}
class Parser {
  struct FieldRef { std::size_t parameter,field; };
  struct Call { std::size_t target; std::vector<std::size_t> arguments; };
  struct Helper {
    std::string name; std::size_t arity; bool forward;
    FieldRef first{}; std::vector<std::pair<bool,FieldRef>> rest;
    Call call{};
  };
  std::vector<std::string> tokens_;
  std::size_t at_=0;
  bool borrow_default_=false;
  std::vector<std::string> fields_;
  std::vector<std::int64_t> values_;
  std::vector<Helper> helpers_;
  std::vector<Call> calls_;
  std::vector<bool> subtract_;
  [[noreturn]] static void bad() { throw std::runtime_error("E_NATIVE_READONLY: unsupported closed class reference profile"); }
  static bool letter(unsigned char c) {return (c>='a'&&c<='z')||(c>='A'&&c<='Z');}
  static bool digit(unsigned char c) {return c>='0'&&c<='9';}
  static bool space(unsigned char c) {return c==' '||c=='\t'||c=='\r'||c=='\n'||c=='\v'||c=='\f';}
  std::string_view peek() const { return at_<tokens_.size()?std::string_view(tokens_[at_]):std::string_view{}; }
  std::string pop() {if(at_>=tokens_.size()) bad();return tokens_[at_++];}
  void need(std::string_view t) {if(pop()!=t)bad();}
  std::string name() {
    auto n=pop();
    if(n.empty()||n.size()>64||!letter(n.front()))bad();
    static constexpr std::string_view reserved[]={"define","class","as","end","pub","let","int","fnc","main","return","new","mut","const","val","self","actor","unsafe","suspends","await","import","void","bool","float","string","true","false","null","if","else","while","for","match","defer","recover","borrow","take","copy","move","ref","deref","unref","task","spawn","send","critical","static","private","constructor","namespace","module","using","with","set","Option","Result","Array","Map","List","RawPointer","Storage"};
    for(auto r:reserved)if(n==r)bad();
    for(unsigned char c:n)if(!letter(c)&&!digit(c)&&c!='_')bad();
    return n;
  }
  std::int64_t number() {
    auto n=pop();std::int64_t v=0;
    if(n.empty()||n.size()>19||!std::all_of(n.begin(),n.end(),[](unsigned char c){return digit(c);}))bad();
    auto r=std::from_chars(n.data(),n.data()+n.size(),v);
    if(r.ec!=std::errc{}||r.ptr!=n.data()+n.size())bad();
    return v;
  }
  std::size_t parameter(const std::vector<std::string>& names) {
    auto n=name();auto it=std::find(names.begin(),names.end(),n);
    if(it==names.end())bad();
    return static_cast<std::size_t>(it-names.begin());
  }
  Call call(const std::vector<std::string>& owners,bool allow_bare) {
    auto n=name();auto f=std::find_if(helpers_.begin(),helpers_.end(),[&](const auto& h){return h.name==n;});
    if(f==helpers_.end()||std::find(owners.begin(),owners.end(),n)!=owners.end())bad();
    Call result{static_cast<std::size_t>(f-helpers_.begin()),{}};
    need("(");
    for(std::size_t i=0;i<f->arity;++i){
      if(i)need(",");
      if(peek()=="borrow!")need("borrow!");
      else if(!allow_bare)bad();
      result.arguments.push_back(parameter(owners));
    }
    need(")");return result;
  }
  void result_type(){if(peek()=="->")need("->");else need(":");need("int");}
  FieldRef field(const std::vector<std::string>& owners){
    auto p=parameter(owners);need(".");auto f=name();auto it=std::find(fields_.begin(),fields_.end(),f);
    if(it==fields_.end())bad();
    return {p,static_cast<std::size_t>(it-fields_.begin())};
  }
  void parse() {
    need("define");need("class");auto cls=name();need("as");
    while(peek()=="pub"){
      if(fields_.size()>=8)bad();
      need("pub");need("let");need("int");auto f=name();
      if(std::find(fields_.begin(),fields_.end(),f)!=fields_.end())bad();
      need("=");auto v=number();need(";");fields_.push_back(f);values_.push_back(v);
    }
    if(fields_.empty())bad();
    need("end");
    while(peek()=="fnc"){
      if(helpers_.size()>=8)bad();
      need("fnc");auto h=name();
      if(h==cls||std::any_of(helpers_.begin(),helpers_.end(),[&](const auto& f){return f.name==h;}))bad();
      need("(");
      // Bounded readonly-only register ABI; each formal has independent
      // checked lexical name and receives an authenticated root pointer.
      std::vector<std::string> formals;
      do {
        if(formals.size()>=6)bad();
        if(peek()=="borrow!")need("borrow!");
        else if(!borrow_default_)bad();
        need(cls);auto p=name();
        if(p==cls||p==h||std::find(formals.begin(),formals.end(),p)!=formals.end()
            ||std::any_of(helpers_.begin(),helpers_.end(),[&](const auto& f){return f.name==p;}))bad();
        formals.push_back(std::move(p));
        if(peek()!=",")break;
        need(",");
      } while(true);
      need(")");result_type();need("{");need("return");
      Helper helper{h,formals.size(),false,{},{},{}};
      if(std::find(formals.begin(),formals.end(),peek())!=formals.end()){
        helper.first=field(formals);
        while(peek()=="+"||peek()=="-"){
          if(helper.rest.size()>=7)bad();
          bool sub=pop()=="-";helper.rest.emplace_back(sub,field(formals));
        }
      }else{
        helper.forward=true;helper.call=call(formals,true);
      }
      helpers_.push_back(std::move(helper));
      need(";");need("}");
    }
    if(helpers_.empty())bad();
    need("pub");need("fnc");need("main");need("(");need(")");result_type();need("{");
    need("let");
    if(peek()==cls&&at_+1<tokens_.size()&&tokens_[at_+1]!="=")need(cls);
    auto p=name();
    if(p==cls||std::any_of(helpers_.begin(),helpers_.end(),[&](const auto& f){return f.name==p;}))bad();
    need("=");need("new");need(cls);need("(");need(")");need(";");
    const std::vector<std::string> roots{p};
    need("return");calls_.push_back(call(roots,borrow_default_));
    while(peek()=="+"||peek()=="-"){
      if(calls_.size()>=8)bad();
      subtract_.push_back(pop()=="-");calls_.push_back(call(roots,borrow_default_));
    }
    need(";");need("}");if(at_!=tokens_.size())bad();
  }
  explicit Parser(std::string_view s) {
    borrow_default_=selected(s);
    if(s.size()>65536)bad();
    oresforge::source::validate_utf8(s);
    // Restrict to ASCII tokens; comments cannot hide Unicode controls or
    // alternate line boundaries. Only line comments are admitted.
    for(unsigned char c:s)if(c>=127||c==0||(c<32&&!space(c)))bad();
    for(std::size_t i=0;i<s.size();){
      auto c=static_cast<unsigned char>(s[i]);
      if(space(c)){++i;continue;}
      if(s.substr(i,2)=="//"){i+=2;while(i<s.size()&&s[i]!='\n'&&s[i]!='\r')++i;continue;}
      auto start=i++;
      if(letter(c)){
        while(i<s.size()&&(letter(s[i])||digit(s[i])||s[i]=='_'))++i;
        // The bang is part of the ownership token only when attached, with
        // a separator before the operand. No spaced bang or mutable upgrade.
        if(s.substr(start,i-start)=="borrow"&&i<s.size()&&s[i]=='!'){
          ++i;if(i>=s.size()||!space(s[i]))bad();
        }
      }
      else if(digit(c)){while(i<s.size()&&digit(s[i]))++i;}
      else if(c=='-'&&i<s.size()&&s[i]=='>')++i;
      else if(std::string_view("{}():;,.=+-").find(c)==std::string_view::npos)bad();
      tokens_.emplace_back(s.substr(start,i-start));
      if(tokens_.size()>1024)bad();
    }
    parse();
  }
  static void arm_const(std::ostringstream& out,std::int64_t n){
    auto u=static_cast<std::uint64_t>(n);
    out<<"  movz x9, #"<<(u&65535)<<"\n";
    for(unsigned shift=16;shift<=48;shift+=16)out<<"  movk x9, #"<<((u>>shift)&65535)<<", lsl #"<<shift<<"\n";
  }
  static constexpr std::string_view xreg[]={"%rdi","%rsi","%rdx","%rcx","%r8","%r9"};
  static bool positional(const Call& call){
    for(std::size_t i=0;i<call.arguments.size();++i)if(call.arguments[i]!=i)return false;
    return true;
  }
  static void x86_forward(std::ostringstream& out,const Helper& h){
    const auto& args=h.call.arguments;
    if(!positional(h.call)){
      // For a single incoming pointer, replication does not overwrite it.
      // Other permutations need a parallel copy; snapshot all input
      // registers then restore the stack before the tail branch.
      if(h.arity==1){
        for(std::size_t i=1;i<args.size();++i)out<<"  movq %rdi, "<<xreg[i]<<"\n";
      }else{
        for(std::size_t i=0;i<h.arity;++i)out<<"  pushq "<<xreg[i]<<"\n";
        for(std::size_t i=0;i<args.size();++i)
          out<<"  movq "<<(h.arity-1-args[i])*8<<"(%rsp), "<<xreg[i]<<"\n";
        out<<"  addq $"<<h.arity*8<<", %rsp\n";
      }
    }
    out<<"  jmp .Lro_"<<h.call.target<<"\n";
  }
  static void arm_forward(std::ostringstream& out,const Helper& h){
    const auto& args=h.call.arguments;
    if(!positional(h.call)){
      if(h.arity==1){
        for(std::size_t i=1;i<args.size();++i)out<<"  mov x"<<i<<", x0\n";
      }else{
        for(std::size_t i=0;i<h.arity;++i)out<<"  mov x"<<9+i<<", x"<<i<<"\n";
        for(std::size_t i=0;i<args.size();++i)out<<"  mov x"<<i<<", x"<<9+args[i]<<"\n";
      }
    }
    out<<"  b .Lro_"<<h.call.target<<"\n";
  }
  static void x86_root_call(std::ostringstream& out,const Call& c){
    for(std::size_t i=0;i<c.arguments.size();++i)out<<"  movq %r12, "<<xreg[i]<<"\n";
    out<<"  call .Lro_"<<c.target<<"\n";
  }
  static void arm_root_call(std::ostringstream& out,const Call& c){
    for(std::size_t i=0;i<c.arguments.size();++i)out<<"  mov x"<<i<<", x19\n";
    out<<"  bl .Lro_"<<c.target<<"\n";
  }
  std::string emit(Arch arch)const{
    std::ostringstream out;out<<".text\n";
    const auto aligned=(values_.size()*8+15)/16*16;
    if(arch==Arch::X86_64){
      for(std::size_t i=0;i<helpers_.size();++i){
        const auto& h=helpers_[i];out<<".Lro_"<<i<<":\n";
        if(h.forward)x86_forward(out,h);
        else {
          out<<"  movq "<<h.first.field*8<<"("<<xreg[h.first.parameter]<<"), %rax\n";
          for(auto [sub,index]:h.rest)
            out<<"  "<<(sub?"subq":"addq")<<" "<<index.field*8<<"("<<xreg[index.parameter]<<"), %rax\n  jo .Lro_overflow\n";
          out<<"  ret\n";
        }
      }
      out<<".globl oresforge_entry\n.type oresforge_entry,@function\noresforge_entry:\n  pushq %r12\n  pushq %r13\n  subq $"<<aligned+8<<", %rsp\n  movq %rsp, %r12\n";
      for(std::size_t i=0;i<values_.size();++i)out<<"  movabsq $"<<values_[i]<<", %rax\n  movq %rax, "<<i*8<<"(%r12)\n";
      x86_root_call(out,calls_[0]);out<<"  movq %rax, %r13\n";
      for(std::size_t i=1;i<calls_.size();++i){x86_root_call(out,calls_[i]);out<<"  "<<(subtract_[i-1]?"subq":"addq")<<" %rax, %r13\n  jo .Lro_overflow\n";}
      out<<"  movq %r13, %rax\n  addq $"<<aligned+8<<", %rsp\n  popq %r13\n  popq %r12\n  ret\n.Lro_overflow:\n  ud2\n.section .note.GNU-stack,\"\",@progbits\n";
    }else if(arch==Arch::ARM64){
      for(std::size_t i=0;i<helpers_.size();++i){
        const auto& h=helpers_[i];out<<".Lro_"<<i<<":\n";
        if(h.forward)arm_forward(out,h);
        else if(h.rest.empty())out<<"  ldr x0, [x"<<h.first.parameter<<", #"<<h.first.field*8<<"]\n  ret\n";
        else {
          out<<"  ldr x9, [x"<<h.first.parameter<<", #"<<h.first.field*8<<"]\n";
          for(auto [sub,index]:h.rest)
            out<<"  ldr x10, [x"<<index.parameter<<", #"<<index.field*8<<"]\n  "<<(sub?"subs":"adds")<<" x9, x9, x10\n  b.vs .Lro_overflow\n";
          out<<"  mov x0, x9\n  ret\n";
        }
      }
      out<<".globl oresforge_entry\n.type oresforge_entry,%function\noresforge_entry:\n  stp x29, x30, [sp, #-16]!\n  stp x19, x20, [sp, #-16]!\n  sub sp, sp, #"<<aligned<<"\n  mov x19, sp\n";
      for(std::size_t i=0;i<values_.size();++i){arm_const(out,values_[i]);out<<"  str x9, [x19, #"<<i*8<<"]\n";}
      arm_root_call(out,calls_[0]);out<<"  mov x20, x0\n";
      for(std::size_t i=1;i<calls_.size();++i){arm_root_call(out,calls_[i]);out<<"  "<<(subtract_[i-1]?"subs":"adds")<<" x20, x20, x0\n  b.vs .Lro_overflow\n";}
      out<<"  mov x0, x20\n  add sp, sp, #"<<aligned<<"\n  ldp x19, x20, [sp], #16\n  ldp x29, x30, [sp], #16\n  ret\n.Lro_overflow:\n  brk #0\n.section .note.GNU-stack,\"\",%progbits\n";
    }else bad();
    // Logical guest call depth before tail-call lowering, not physical stack depth.
    std::vector<std::size_t> rank;
    rank.reserve(helpers_.size());
    for(const auto& h:helpers_)rank.push_back(h.forward?rank.at(h.call.target)+1:1);
    std::size_t root_rank=1;
    for(auto target:calls_)root_rank=std::max(root_rank,rank.at(target.target)+1);
    // Informational comment, excluding padding, saved registers and ABI frames.
    out<<(arch==Arch::X86_64?"# ":"// ")
       <<"ATTO_READONLY_RESOURCE_V1 root_objects=1 root_payload_bytes="
       <<values_.size()*8<<" guest_call_depth="<<root_rank<<" heap_ops=0\n";
    return out.str();
  }
 public:
  static std::string compile(std::string_view s,Arch a){return Parser(s).emit(a);}
};
inline std::string compile(std::string_view s,Arch a){return Parser::compile(s,a);}
}
