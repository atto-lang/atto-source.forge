#pragma once

// Explicit capability profile. Emit checked i64 operations in source order,
// with compiler-generated ids only. Unreachable arms are type checked but
// their effects remain in the corresponding branch in the compiled program.
#include "atto/hosted_static_stdio_v1.hpp"
#include "atto/list_pattern_guest.hpp"
#include "atto/primitive_spelling.hpp"
#include <map>
#include <utility>

namespace atto::forge::hosted_expression {
using scalar::Kind;
using Name = std::string_view;
struct Rejected {
  Name code;
  std::size_t offset;
};

class Compiler {
  struct Local { std::string id; bool writable; };
  struct Function { std::string id; std::size_t arity; };
  const Name source;
  const scalar::Lexed lex;
  std::size_t pos=0, serial=0;
  std::map<Name,Local> locals;
  std::map<Name,Function> functions;
  std::string code=R"guest(#include <atto/checked_i64.hpp>
#include <charconv>
#include <cstdlib>
#include <limits>
extern "C" int atto_host_stdout_record(const unsigned char*, std::size_t);
using atto::forge::i64;
inline i64 checked(std::optional<i64> value) {
  if (!value) std::exit(70);
  return *value;
}
inline void emit(const unsigned char* bytes, std::size_t count) {
  if (atto_host_stdout_record(bytes,count)) std::exit(74);
}
inline void println(i64 value) {
  char bytes[21];
  const auto converted=std::to_chars(bytes,bytes+20,value);
  if (converted.ec!=std::errc{}) std::exit(70);
  *converted.ptr='\n';
  emit(reinterpret_cast<const unsigned char*>(bytes),converted.ptr+1-bytes);
}
)guest";

  const scalar::Token& token() const { return lex.tokens[pos]; }
  Name peek() const { return source.substr(token().offset,token().length); }
  [[noreturn]] void reject(Name code="E_HOSTED_EXPRESSION_PROFILE") const {
    throw Rejected{code,token().offset};
  }
  bool take(Name value) {
    if(peek()!=value) return false;
    ++pos;
    return true;
  }
  void need(Name value) { if(!take(value)) reject(); }
  bool int_type() {
    if(token().kind!=Kind::name || resolve_primitive(peek())!="int") return false;
    ++pos;
    return true;
  }
  Name identifier() {
    const Name name=peek();
    if(token().kind!=Kind::name || name=="stdio" || name=="main" ||
       primitive_name(name) || list_guest::reserved(name)) reject("E_BINDING");
    ++pos;
    return name;
  }
  std::string fresh() { return "v"+std::to_string(serial++); }
  void declare(Name name,const std::string& id,bool writable) {
    if(functions.contains(name) || !locals.emplace(name, Local{id,writable}).second)
      reject("E_DUPLICATE_LOCAL");
  }
  std::string temp(const std::string& rhs) {
    auto id=fresh();
    code+="const i64 "+id+" = "+rhs+";\n";
    return id;
  }

  std::string atom(unsigned depth) {
    if(depth>32) reject("E_DEPTH_LIMIT");
    const bool negative=take("-");
    if(token().kind==Kind::integer) {
      const auto digits=source_decimal_digits(peek());
      if(!digits) reject("E_LITERAL_OUT_OF_RANGE");
      const auto n=parse_decimal_i64((negative?"-":"")+*digits);
      if(!n) reject("E_LITERAL_OUT_OF_RANGE");
      ++pos;
      return *n==std::numeric_limits<i64>::min()?
        "std::numeric_limits<i64>::min()":"i64{"+std::to_string(*n)+"}";
    }
    if(negative) return temp("checked(atto::forge::checked_neg("+atom(depth+1)+"))");
    if(take("(")) {
      auto value=expression(depth+1);
      need(")");
      return value;
    }
    const Name name=identifier();
    if(!take("(")) {
      const auto local=locals.find(name);
      if(local==locals.end()) reject("E_UNBOUND_LOCAL");
      return local->second.id;
    }
    // Only completed functions are visible, bounding the native call stack.
    const auto fn=functions.find(name);
    if(fn==functions.end()) reject("E_UNKNOWN_FUNCTION");
    std::size_t arity=0;
    std::string args;
    if(!take(")")) {
      do {
        if(arity++) args+=",";
        args+=expression(depth+1);
      } while(take(","));
      need(")");
    }
    if(arity!=fn->second.arity) reject("E_CALL_ARITY");
    return temp(fn->second.id+"("+args+")");
  }
  std::string expression(unsigned depth=0, int minimum=0) {
    auto lhs=atom(depth);
    while(true) {
      const auto op=token().kind;
      const int priority=op==Kind::star?2:op==Kind::plus || op==Kind::minus?1:0;
      if(priority<=minimum) return lhs;
      ++pos;
      const auto rhs=expression(depth+1,priority);
      const std::string fn=op==Kind::star?"checked_mul":op==Kind::plus?"checked_add":"checked_sub";
      lhs=temp("checked(atto::forge::"+fn+"("+lhs+","+rhs+"))");
    }
  }
  std::string comparison() {
    const auto lhs=expression();
    std::string op;
    if(take("==")) op="==";
    else if(take("!=")) op="!=";
    else if(token().kind==Kind::gt || token().kind==Kind::lt) {
      const auto end=token().offset+1;
      op=peek();
      ++pos;
      if(token().offset==end && take("=")) op+="=";
    } else reject("E_BOOL_OPERAND");
    return lhs+op+expression();
  }
  void print() {
    need("."); need("println"); need("(");
    if(token().kind==Kind::quoted) {
      const auto bytes=hosted_stdio::decode_literal(peek());
      if(!bytes) reject("E_STRING_LITERAL");
      ++pos;
      code+="{static constexpr unsigned char data[]={";
      for(unsigned char b:*bytes) code+=std::to_string(static_cast<unsigned>(b))+",";
      code+="10};emit(data,sizeof data);}\n";
    } else {
      const auto value=expression();
      code+="println("+value+");\n";
    }
    need(")"); need(";");
  }

  // Accept a fall-through conditional, but never an implicit function return.
  bool block(unsigned depth) {
    if(depth>24) reject("E_DEPTH_LIMIT");
    const auto outer=locals;
    bool returned=false;
    while(peek()!="}" && peek()!="else" && peek()!="fi" && peek()!="done") {
      if(returned || token().kind==Kind::end) reject();
      if(take("if")) {
        const auto test=comparison();
        need("do");
        code+="if ("+test+") {\n";
        const bool yes=block(depth+1);
        if(take("else")) {
          code+="} else {\n";
          const bool no=block(depth+1);
          returned=yes && no;
        }
        need("fi");
        code+="}\n";
      } else if(take("while")) {
        code+="for (;;) {\n";
        const auto test=comparison();
        need("do");
        code+="if (!("+test+")) break;\n";
        block(depth+1);
        need("done");
        code+="}\n";
      } else if(peek()=="val" || peek()=="let") {
        const bool writable=take("let");
        if(!writable) need("val");
        int_type();
        const auto name=identifier();
        need("=");
        const auto rhs=expression();
        need(";");
        const auto id=fresh();
        declare(name,id,writable);
        code+="[[maybe_unused]] ";
        if(!writable) code+="const ";
        code+="i64 "+id+" = "+rhs+";\n";
      } else if(take("set")) {
        const auto var=locals.find(identifier());
        if(var==locals.end()) reject("E_UNBOUND_LOCAL");
        if(!var->second.writable) reject("E_IMMUTABLE");
        need("<-");
        const auto value=expression();
        need(";");
        code+=var->second.id+" = "+value+";\n";
      } else if(take("stdio")) {
        print();
      } else if(take("return")) {
        const auto value=expression();
        need(";");
        code+="return "+value+";\n";
        returned=true;
      } else reject();
    }
    locals=outer;
    return returned;
  }
  bool function() {
    const bool exported=take("pub");
    need("fnc");
    const bool entry=take("main");
    if(exported && !entry) reject();
    const Name name=entry?"main":identifier();
    if(functions.contains(name)) reject("E_DUPLICATE_FUNCTION");
    locals.clear();
    const auto id=entry?"entry":fresh();
    code+="[[maybe_unused]] static i64 "+id+"(";
    need("(");
    if(!take(")")) {
      if(entry) reject();
      do {
        if(!int_type()) reject();
        const auto arg=identifier();
        if(arg==name) reject("E_BINDING");
        const auto local=fresh();
        if(!locals.empty()) code+=",";
        declare(arg,local,false);
        code+="[[maybe_unused]] i64 "+local;
      } while(take(","));
      need(")");
    }
    code+=") {\n";
    need(":"); if(!int_type()) reject();
    need("{");
    if(!block(0)) reject("E_MISSING_RETURN");
    need("}");
    code+="}\n";
    functions.emplace(name,Function{id,locals.size()});
    return entry;
  }
public:
  explicit Compiler(Name text):source(text),lex(scalar::tokenize(text)) {}
  std::string run() {
    if(!lex.ok()) throw Rejected{"E_PARSE_LEXICAL",lex.error_offset};
    while(!function()) {}
    if(token().kind!=Kind::end) reject();
    code+="int main(){const i64 result=entry();return result>=0 && result<=63?static_cast<int>(result):70;}\n";
    if(code.size()>65536) reject("E_SOURCE_LIMIT");
    return std::move(code);
  }
};
inline std::string compile(Name source) { return Compiler(source).run(); }
} // namespace atto::forge::hosted_expression
