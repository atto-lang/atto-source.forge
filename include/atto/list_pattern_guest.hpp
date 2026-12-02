#pragma once
// Restricted real .atto -> C++20 -> native guest compiler path for List<int>
// structural matching. NOT the general std.pattern runtime, not a host matcher.
// All source bytes are parsed and checked before generated C++ is emitted;
// names and source snippets are NEVER interpolated into generated code.
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace atto::forge::list_guest {
enum class Error { none, source, unsupported, binding, budget, range, reserved, type };
[[nodiscard]] constexpr std::string_view error_name(Error value) noexcept {
  switch (value) {
    case Error::none: return "NONE";
    case Error::source: return "E_PATTERN_SOURCE";
    case Error::unsupported: return "E_UNSUPPORTED";
    case Error::binding: return "E_PATTERN_BINDING";
    case Error::budget: return "E_PATTERN_BUDGET";
    case Error::range: return "E_INTEGER_RANGE";
    case Error::reserved: return "E_RESERVED";
    case Error::type: return "E_TYPE";
  }
  return "E_PATTERN_UNKNOWN";
}
inline constexpr std::size_t max_source = 16 * 1024;
inline constexpr std::size_t max_tokens = 512;
inline constexpr std::size_t max_values = 32;
inline constexpr std::size_t max_fixed = 16;
inline constexpr std::size_t max_output = 32 * 1024;

struct Token { std::string_view text; std::size_t offset = 0; };
struct Lexed {
  std::vector<Token> tokens;
  Error error = Error::none;
  std::size_t offset = 0;
};

// Tokenizer rejects unknown punctuation and arbitrary user code. No strings,
// custom functions, generics besides the exact List<int> and match<int>, or
// calls other than the canonical literal List.of constructor are permitted.
[[nodiscard]] inline Lexed lex(std::string_view source) {
  Lexed out;
  if (source.size() > max_source) {
    out.error = Error::budget; out.offset = max_source; return out;
  }
  auto alpha = [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
  };
  auto digit = [](char c) { return c >= '0' && c <= '9'; };
  for (std::size_t i = 0; i < source.size();) {
    const char c = source[i];
    if (c == ' ' || c == '\n' || c == '\r' || c == '\t') { ++i; continue; }
    if (i + 1 < source.size() && source.substr(i, 2) == "//") {
      i += 2;
      while (i < source.size() && source[i] != '\n') ++i;
      continue;
    }
    if (i + 1 < source.size() && source.substr(i, 2) == "/*") {
      i += 2;
      const auto end = source.find("*/", i);
      if (end == std::string_view::npos) {
        out.error = Error::source; out.offset = i - 2; return out;
      }
      i = end + 2; continue;
    }
    if (out.tokens.size() >= max_tokens) {
      out.error = Error::budget; out.offset = i; return out;
    }
    const auto start = i;
    if (alpha(c)) {
      while (i < source.size() && (alpha(source[i]) || digit(source[i]))) ++i;
    } else if (digit(c)) {
      while (i < source.size() && digit(source[i])) ++i;
    } else if (source.substr(i,3) == "...") {
      i += 3;
    } else if (source.substr(i,2) == "->" || source.substr(i,2) == ">=" ||
               source.substr(i,2) == "<=" || source.substr(i,2) == "==" ||
               source.substr(i,2) == "!=") {
      i += 2;
    } else if (std::string_view("(){}:;,<>=.+-_").find(c) != std::string_view::npos) {
      ++i;
    } else {
      out.error = Error::unsupported; out.offset = start; return out;
    }
    out.tokens.push_back({source.substr(start,i-start),start});
  }
  out.tokens.push_back({"<eof>",source.size()});
  return out;
}
enum class AtomKind { any, literal, capture, rest };
struct Atom {
  AtomKind kind=AtomKind::any;
  std::int64_t value=0;
  std::string name;
  // Absent only for a wildcard or the homogeneous legacy List profile.
  std::optional<bool> boolean_type;
};
struct Term { std::optional<std::size_t> capture; std::int64_t value=0; };
struct Guard { std::size_t capture=0; std::string comparison; std::int64_t value=0; };
struct Program {
  std::vector<std::int64_t> list;
  std::vector<bool> tuple_types;
  std::vector<Atom> fixed;
  std::vector<Atom> sequence;
  bool leading=false, trailing=false, interior=false, tuple=false;
  std::vector<Term> result;
  std::optional<Guard> guard;
  std::int64_t fallback=0;
};
struct Parsed {
  Program program;
  Error error=Error::none;
  std::size_t offset=0;
  [[nodiscard]] bool ok() const noexcept { return error==Error::none; }
};
[[nodiscard]] inline bool reserved(std::string_view s) noexcept {
  // Keep this conservative list in sync with atto-source.rs parser::RESERVED.
  constexpr std::string_view words[] = {
    "define",
    "def",
    "module",
    "namespace",
    "contract",
    "conforms",
    "class",
    "struct",
    "interface",
    "trait",
    "type",
    "types",
    "typeof",
    "abstract",
    "extends",
    "implements",
    "impl",
    "import",
    "from",
    "as",
    "using",
    "fnc",
    "routine",
    "pure",
    "async",
    "suspends",
    "generator",
    "yield",
    "nlex",
    "return",
    "begin",
    "self",
    "super",
    "static",
    "pub",
    "private",
    "const",
    "val",
    "let",
    "mut",
    "set", "unsafe", "external", "export", "internal", "supervisor", "mailmen", "theatre", "ensemble", "on", "when", "copy", "move", "seq", "susp", "task", "sync", "with", "make", "and", "or", "xor", "int", "i64", "bool", "string", "List", "Option", "Result",
    "if",
    "guard",
    "then",
    "else",
    "elif",
    "elseif",
    "fi",
    "do",
    "done",
    "end",
    "while",
    "for",
    "of",
    "loop",
    "block",
    "break",
    "continue",
    "switch",
    "match",
    "maybe",
    "matches",
    "over",
    "default",
    "try",
    "catch",
    "finally",
    "throw",
    "raise",
    "panic",
    "recover",
    "trap",
    "defer",
    "actor",
    "persistent",
    "durable",
    "isoactor",
    "shared",
    "untrusted",
    "spawn",
    "stop",
    "rt",
    "await",
    "nb",
    "cb",
    "select",
    "readch",
    "writech",
    "eq",
    "neq",
    "is",
    "new",
    "true",
    "false",
    "null",
    "void",
    "obj",
    "arr",
    "cpu",
    "gpu",
    "quantum"
  };
  for (auto word:words) if (s==word) return true;
  return s=="_";
}
class Parser {
  const std::vector<Token>& ts_;
  std::size_t at_=0;
  Parsed out_;
  [[nodiscard]] std::string_view peek() const { return ts_[at_].text; }
  [[nodiscard]] std::size_t offset() const { return ts_[at_].offset; }
  void fail(Error error) {
    if (out_.ok()) { out_.error=error; out_.offset=offset(); }
  }
  [[nodiscard]] bool eat(std::string_view text) {
    if (peek()!=text) return false;
    if (text!="<eof>") ++at_;
    return true;
  }
  [[nodiscard]] bool need(std::string_view text) {
    if (eat(text)) return true;
    fail(Error::unsupported); return false;
  }
  [[nodiscard]] std::optional<std::string> ident() {
    const auto text=peek();
    if (text.empty() || !((text[0]>='a' && text[0]<='z') ||
           (text[0]>='A' && text[0]<='Z') || text[0]=='_')) {
      fail(Error::unsupported); return std::nullopt;
    }
    if (reserved(text)) { fail(Error::reserved); return std::nullopt; }
    ++at_; return std::string(text);
  }
  [[nodiscard]] std::optional<std::int64_t> number() {
    const auto start=offset();
    const bool negative=eat("-");
    const auto value=peek();
    if (value.empty() || value[0]<'0' || value[0]>'9') {
      fail(Error::range); return std::nullopt;
    }
    std::string signed_text;
    if (negative) signed_text="-";
    signed_text+=value;
    std::int64_t n=0;
    const auto [end,ec]=std::from_chars(signed_text.data(),
        signed_text.data()+signed_text.size(),n);
    if (ec!=std::errc{} || end!=signed_text.data()+signed_text.size()) {
      fail(Error::range); out_.offset=start; return std::nullopt;
    }
    ++at_; return n;
  }
  [[nodiscard]] std::optional<bool> scalar_type() {
    if (eat("int")) return false;
    if (out_.program.tuple && eat("bool")) return true;
    fail(Error::unsupported); return std::nullopt;
  }
  [[nodiscard]] std::optional<std::int64_t> scalar_value(bool& boolean) {
    boolean=false;
    if (out_.program.tuple && eat("true")) { boolean=true; return 1; }
    if (out_.program.tuple && eat("false")) { boolean=true; return 0; }
    return number();
  }
  [[nodiscard]] bool parse_pattern() {
    if (!need(out_.program.tuple ? "Tuple" : "List") ||
        !need(".") || !need("of") || !need("(")) return false;
    std::vector<Atom> sequence;
    std::size_t source_items=0;
    while (peek()!=")") {
      if (++source_items>max_fixed+2 || sequence.size()>=max_fixed+2) {
        fail(Error::budget); return false;
      }
      Atom atom;
      if (eat("...")) {
        if (eat("(")) {
          std::size_t segments=0;
          do {
            if (++segments>max_fixed) { fail(Error::budget); return false; }
            const auto count_text=peek();
            if (count_text.empty() || count_text.front()<'0' ||
                count_text.front()>'9') { fail(Error::source); return false; }
            std::size_t count=0;
            const auto [last,ec]=std::from_chars(count_text.data(),
                count_text.data()+count_text.size(),count);
            if (ec!=std::errc{} || last!=count_text.data()+count_text.size() ||
                count>max_fixed) { fail(Error::budget); return false; }
            ++at_;
            if (!need("of")) return false;
            Atom repeated;
            if (eat("_")) {
              repeated.kind=AtomKind::any;
            } else if (peek()=="int" || (out_.program.tuple && peek()=="bool")) {
              const auto ty=scalar_type();
              if (!ty) return false;
              if (out_.program.tuple) repeated.boolean_type=*ty;
            } else if (eat("is")) {
              const auto ty=scalar_type();
              if (!ty) return false;
              if (out_.program.tuple) repeated.boolean_type=*ty;
            } else if (out_.program.tuple && (peek()=="true" || peek()=="false")) {
              bool boolean=false;
              const auto value=scalar_value(boolean);
              if (!value || !boolean) return false;
              repeated.kind=AtomKind::literal;
              repeated.boolean_type=true;
              repeated.value=*value;
            } else if (peek()=="-" ||
                       (!peek().empty() && peek().front()>='0' && peek().front()<='9')) {
              const auto value=number();
              if (!value) return false;
              repeated.kind=AtomKind::literal; repeated.value=*value;
              if (out_.program.tuple) repeated.boolean_type=false;
            } else { fail(Error::unsupported); return false; }
            // Validate even zero-width repeats; no named/repeated binding,
            // nested pattern or unbounded rest is admitted in this profile.
            if (eat("as")) { fail(Error::binding); return false; }
            std::size_t fixed_count=0;
            for (const auto& item:sequence)
              if (item.kind!=AtomKind::rest) ++fixed_count;
            if (fixed_count>max_fixed || count>max_fixed-fixed_count ||
                count>max_fixed+2-sequence.size()) { fail(Error::budget); return false; }
            for (std::size_t i=0;i<count;++i) sequence.push_back(repeated);
          } while (eat(","));
          if (!need(")")) return false;
          if (peek()==")") break;
          if (!need(",")) return false;
          if (peek()==")") { fail(Error::source); return false; }
          continue;
        }
        atom.kind=AtomKind::rest;
      } else if (eat("_")) {
        atom.kind=AtomKind::any;
      } else if (eat("is")) {
        const auto ty=scalar_type();
        if (!ty) return false;
        if (out_.program.tuple) atom.boolean_type=*ty;
        if (eat("as")) {
          if (!need("val")) return false;
          const auto n=ident();
          if (!n) return false;
          atom.kind=AtomKind::capture;
          atom.name=*n;
        }
      } else if (out_.program.tuple && (peek()=="true" || peek()=="false")) {
        bool boolean=false;
        const auto value=scalar_value(boolean);
        if (!value || !boolean) return false;
        atom.kind=AtomKind::literal; atom.boolean_type=true;
        atom.value=*value;
      } else if (peek()=="-" ||
                 (!peek().empty() && peek().front()>='0' && peek().front()<='9')) {
        const auto value=number();
        if (!value) return false;
        atom.kind=AtomKind::literal; atom.value=*value;
        if (out_.program.tuple) atom.boolean_type=false;
      } else {
        // A template call, callback or foreign value is unsupported
        // syntax here, NOT a malformed signed integer literal.
        fail(Error::unsupported); return false;
      }
      sequence.push_back(std::move(atom));
      if (peek()==")") break;
      if (!need(",")) return false;
      if (peek()==")") { fail(Error::source); return false; }
    }
    if (!need(")")) return false;
    for (std::size_t i=1;i<sequence.size();++i) {
      if (sequence[i-1].kind==AtomKind::rest &&
          sequence[i].kind==AtomKind::rest) {
        fail(Error::source); return false;
      }
    }
    if (out_.program.tuple) {
      for (const auto& atom:sequence) {
        if (atom.kind==AtomKind::rest) { fail(Error::source); return false; }
      }
    }
    out_.program.leading=!sequence.empty() && sequence.front().kind==AtomKind::rest;
    out_.program.trailing=sequence.size()>1 && sequence.back().kind==AtomKind::rest;
    for (std::size_t i=0;i<sequence.size();++i) {
      const auto& atom=sequence[i];
      if (atom.kind==AtomKind::rest) {
        if (i>0 && i+1<sequence.size()) out_.program.interior=true;
        continue;
      }
      if (atom.kind==AtomKind::capture) {
        for (const auto& previous:out_.program.fixed)
          if (previous.kind==AtomKind::capture && previous.name==atom.name) {
            fail(Error::binding); return false;
          }
      }
      out_.program.fixed.push_back(atom);
    }
    if (out_.program.fixed.size()>max_fixed || sequence.size()>max_fixed+2) {
      fail(Error::budget); return false;
    }
    out_.program.sequence=std::move(sequence);
    return true;
  }
  [[nodiscard]] std::optional<std::size_t> captured(std::string_view text) const {
    for (std::size_t i=0;i<out_.program.fixed.size();++i)
      if (out_.program.fixed[i].kind==AtomKind::capture &&
          out_.program.fixed[i].name==text) return i;
    return std::nullopt;
  }
  [[nodiscard]] bool parse_arm_result() {
    while (true) {
      if (out_.program.result.size()>=max_fixed) {
        fail(Error::budget); return false;
      }
      Term term;
      const auto name=peek();
      if (!name.empty() && ((name[0]>='a' && name[0]<='z') ||
          (name[0]>='A' && name[0]<='Z') || name[0]=='_')) {
        term.capture=captured(name);
        if (!term.capture) { fail(Error::binding); return false; }
        if (out_.program.fixed[*term.capture].boolean_type.value_or(false)) {
          fail(Error::type); return false;
        }
        ++at_;
      } else {
        const auto value=number();
        if (!value) return false;
        term.value=*value;
      }
      out_.program.result.push_back(term);
      if (!eat("+")) break;
    }
    return true;
  }
 public:
  explicit Parser(const std::vector<Token>& tokens):ts_(tokens){}
  [[nodiscard]] Parsed parse() {
    if (eat("pub")) { /* explicit visibility is accepted */ }
    if (!need("fnc") || !need("main") || !need("(") ||
        !need(")") || !need(":") || !need("int") || !need("{") ||
        !need("val")) return out_;
    const auto variable=ident();
    if (!variable || !need(":")) return out_;
    std::size_t arity=0;
    if (eat("Tuple")) {
      out_.program.tuple=true;
      if (!need("<")) return out_;
      if (!eat(">")) {
        do {
          if (++arity>max_fixed) { fail(Error::budget); return out_; }
          const auto ty=scalar_type();
          if (!ty) return out_;
          out_.program.tuple_types.push_back(*ty);
          if (eat(">")) break;
          if (!need(",")) return out_;
        } while (true);
      }
    } else if (!need("List") || !need("<") || !need("int") || !need(">")) {
      return out_;
    }
    if (!need("=")) return out_;
    if (!out_.program.tuple && (!need("List") || !need(".") || !need("of")))
      return out_;
    if (!need("(")) return out_;
    bool comma=false;
    while (peek()!=")") {
      if (out_.program.list.size()>=max_values) {
        fail(Error::budget); return out_;
      }
      bool boolean=false;
      const auto item=scalar_value(boolean);
      if (!item) return out_;
      if (out_.program.tuple && out_.program.list.size()<arity &&
          boolean!=out_.program.tuple_types[out_.program.list.size()]) {
        fail(Error::type); return out_;
      }
      out_.program.list.push_back(*item);
      if (peek()==")") break;
      if (!need(",")) return out_;
      comma=true;
      if (peek()==")") {
        if (out_.program.tuple) break;
        fail(Error::source); return out_;
      }
    }
    if (out_.program.tuple &&
        (out_.program.list.size()!=arity || (arity==1 && !comma))) {
      fail(Error::source); return out_;
    }
    if (!need(")") || !need(";") || !need("return") ||
        !need("match") || !need("<") || !need("int") ||
        !need(">") || !need(*variable) || !need("over") ||
        !need("on") || !parse_pattern()) return out_;
    if (eat("when")) {
      const auto name=peek();
      const auto index=captured(name);
      if (!index) { fail(Error::binding); return out_; }
      ++at_;
      const auto op=peek();
      if (op!=">" && op!=">=" && op!="<" && op!="<=" &&
          op!="eq" && op!="neq") { fail(Error::unsupported); return out_; }
      ++at_;
      bool boolean=false;
      const auto value=scalar_value(boolean);
      if (!value) return out_;
      const bool expected=out_.program.fixed[*index].boolean_type.value_or(false);
      if (boolean!=expected || (expected && op!="eq" && op!="neq")) {
        fail(Error::type); return out_;
      }
      out_.program.guard=Guard{*index,op=="eq"?"==":op=="neq"?"!=":std::string(op),*value};
    }
    if (!need("->") || !parse_arm_result() || !need(",") ||
        !need("on") || !need("_") || !need("->")) return out_;
    if (captured(peek())) { fail(Error::binding); return out_; }
    const auto fallback=number();
    if (!fallback) return out_;
    out_.program.fallback=*fallback;
    if (!need("end") || !need(";") || !need("}") || !need("<eof>"))
      return out_;
    return out_;
  }
};

struct Compiled {
  bool candidate=false;
  Error error=Error::none;
  std::size_t offset=0;
  std::string source;
  [[nodiscard]] bool ok() const noexcept { return candidate && error==Error::none; }
};
[[nodiscard]] inline bool is_candidate(std::string_view source) {
  // Inspect actual tokens, not raw text: an existing scalar program must
  // not switch compiler profiles merely because a comment says "List<int>".
  const auto tokens=lex(source);
  const auto& ts=tokens.tokens;
  bool tuple_type=false,tuple_arm=false;
  for (std::size_t i=0;i+3<ts.size();++i) {
    if (ts[i].text=="Tuple" && ts[i+1].text=="<") tuple_type=true;
    if (ts[i].text=="on" && ts[i+1].text=="Tuple" &&
        ts[i+2].text=="." && ts[i+3].text=="of") tuple_arm=true;
    if (ts[i].text=="List" && ts[i+1].text=="<" &&
        ts[i+2].text=="int" && ts[i+3].text==">") return true;
    if (ts[i].text=="List" && ts[i+1].text=="." &&
        ts[i+2].text=="of" && ts[i+3].text=="(") return true;
  }
  return tuple_type && tuple_arm;
}
[[nodiscard]] inline std::string int_text(std::int64_t value) {
  return value==std::numeric_limits<std::int64_t>::min() ?
      "std::numeric_limits<std::int64_t>::min()" : std::to_string(value);
}
// Emit bounded suffix DP in the guest, not a compile-time match or
// runtime source interpreter. All generated offsets and dimensions are
// compiler-owned; only checked signed integers are interpolated.
inline void emit_interior(std::string& out,const Program& p) {
  const auto m=p.sequence.size(), n=p.list.size();
  const auto row=[](std::size_t i) { return "dp["+std::to_string(i)+"]"; };
  out+="  std::array<std::array<bool,"+std::to_string(n+1)+">,"+
       std::to_string(m+1)+"> dp{};\n";
  out+="  "+row(m)+"["+std::to_string(n)+"]=true;\n";
  for (std::size_t i=m;i-->0;) {
    const auto& a=p.sequence[i];
    if (a.kind==AtomKind::rest) {
      out+="  "+row(i)+"[values.size()]="+row(i+1)+"[values.size()];\n"
           "  for(std::size_t j=values.size();j-->0;) "+
           row(i)+"[j]="+row(i+1)+"[j]||"+row(i)+"[j+1];\n";
    } else {
      out+="  for(std::size_t j=0;j<values.size();++j) "+row(i)+"[j]=";
      if (a.kind==AtomKind::literal) out+="(values[j]=="+int_text(a.value)+")&&";
      out+=row(i+1)+"[j+1];\n";
    }
  }
  out+="  if(dp[0][0]) {\n"
       "    std::size_t cursor=0;\n"
       "    std::array<std::size_t,"+std::to_string(p.fixed.size())+"> positions{};\n"
       "    (void)positions;\n";
  std::size_t fixed_index=0;
  for (std::size_t i=0;i<m;++i) {
    if (p.sequence[i].kind==AtomKind::rest) {
      // Shortest feasible split. The explicit bounds check also prevents
      // out-of-range access should a future emitter violate the DP invariant.
      out+="    while(cursor<values.size()&&!"+row(i+1)+"[cursor]) ++cursor;\n"
           "    if(cursor>values.size()||!"+row(i+1)+"[cursor]) return 71;\n";
    } else {
      out+="    if(cursor>=values.size()) return 71;\n"
           "    positions["+std::to_string(fixed_index++)+"]=cursor++;\n";
    }
  }
  out+="    if(cursor!=values.size()) return 71;\n";
  const auto captured=[](std::size_t index) {
    return "values[positions["+std::to_string(index)+"]]";
  };
  if (p.guard) {
    out+="    if("+captured(p.guard->capture)+p.guard->comparison+
         int_text(p.guard->value)+") {\n";
  }
  const auto operand=[&](const Term& t) {
    return t.capture ? captured(*t.capture) : int_text(t.value);
  };
  out+="    auto total=atto::forge::i64{"+operand(p.result[0])+"};\n";
  for (std::size_t i=1;i<p.result.size();++i) {
    const auto temp="sum"+std::to_string(i);
    out+="    auto "+temp+"=atto::forge::checked_add(total,"+operand(p.result[i])+");\n"
         "    if(!"+temp+"){std::fputs(\"E_OVERFLOW\\n\",stderr);return 70;}\n"
         "    total=*"+temp+";\n";
  }
  out+="    std::printf(\"%lld\\n\",static_cast<long long>(total));\n"
       "    return 0;\n";
  if (p.guard) out+="    }\n";
  out+="  }\n";
  // Guard failure falls directly into the ordinary fallback, not a retry.
}

// Typed local-only tuple lowering: no type erasure or runtime coercion.
// The scalar annotation determines native local types; names are generated
// exclusively from compiler-owned indices, never user identifiers.
inline void emit_tuple(std::string& out,const Program& p) {
  const auto local=[](std::size_t i){return "item"+std::to_string(i);};
  const auto literal=[](bool boolean,std::int64_t value){
    return boolean ? std::string(value?"true":"false") : int_text(value);
  };
  for (std::size_t i=0;i<p.list.size();++i) {
    const bool boolean=p.tuple_types[i];
    out+="  const "+std::string(boolean?"bool":"atto::forge::i64")+" "+
        local(i)+"="+literal(boolean,p.list[i])+";\n  (void)"+local(i)+";\n";
  }
  bool compatible=p.fixed.size()==p.list.size();
  if (compatible) {
    for (std::size_t i=0;i<p.fixed.size();++i)
      if (p.fixed[i].boolean_type && *p.fixed[i].boolean_type!=p.tuple_types[i]) {
        compatible=false; break;
      }
  }
  if (!compatible) return;
  out+="  if(true";
  for (std::size_t i=0;i<p.fixed.size();++i)
    if (p.fixed[i].kind==AtomKind::literal)
      out+=" && "+local(i)+"=="+literal(p.tuple_types[i],p.fixed[i].value);
  out+=") {\n";
  if (p.guard)
    out+="    if("+local(p.guard->capture)+p.guard->comparison+
      literal(p.tuple_types[p.guard->capture],p.guard->value)+") {\n";
  const auto operand=[&](const Term& t) {
    return t.capture ? local(*t.capture) : int_text(t.value);
  };
  out+="    auto total=atto::forge::i64{"+operand(p.result[0])+"};\n";
  for (std::size_t i=1;i<p.result.size();++i) {
    const auto temp="sum"+std::to_string(i);
    out+="    auto "+temp+"=atto::forge::checked_add(total,"+operand(p.result[i])+");\n"
         "    if(!"+temp+"){std::fputs(\"E_OVERFLOW\\n\",stderr);return 70;}\n"
         "    total=*"+temp+";\n";
  }
  out+="    std::printf(\"%lld\\n\",static_cast<long long>(total));\n    return 0;\n";
  if (p.guard) out+="    }\n";
  out+="  }\n";
}

[[nodiscard]] inline std::string emit(const Program& p) {
  std::string out="#include <atto/checked_i64.hpp>\n"
      "#include <array>\n#include <cstdint>\n#include <cstdio>\n"
      "#include <optional>\n#include <cstddef>\n#include <limits>\n"
      "int main() {\n";
  if (p.tuple) {
    emit_tuple(out,p);
    out+="  std::printf(\"%lld\\n\",static_cast<long long>("+int_text(p.fallback)+"));\n"
         "  return 0;\n}\n";
    return out;
  }
  out+="  const std::array<atto::forge::i64,"+std::to_string(p.list.size())+"> values{";
  for (std::size_t i=0;i<p.list.size();++i) {
    if (i) out+=",";
    if (p.list[i]==std::numeric_limits<std::int64_t>::min()) out+="std::numeric_limits<std::int64_t>::min()";
    else out+=std::to_string(p.list[i]);
  }
  out+="};\n  (void)values;\n";
  const auto fixed=p.fixed.size(), n=p.list.size();
  const auto fallback=[&]() {
    out+="  std::printf(\"%lld\\n\",static_cast<long long>("+int_text(p.fallback)+"));\n"
         "  return 0;\n";
  };
  if (p.interior) {
    emit_interior(out,p);
  } else if (n>=fixed) {
    out+="  for (std::size_t start=0;start<="+std::to_string(n-fixed)+";++start) {\n";
    if (!p.leading) out+="    if(start!=0) continue;\n";
    if (!p.trailing) out+="    if(start+"+std::to_string(fixed)+"!=values.size()) continue;\n";
    out+="    if (";
    bool first=true;
    for (std::size_t i=0;i<fixed;++i) {
      const auto& atom=p.fixed[i];
      if (atom.kind!=AtomKind::literal) continue;
      if (!first) out+=" && ";
      first=false;
      out+="values[start+"+std::to_string(i)+"]=="+int_text(atom.value);
    }
    if (first) out+="true";
    out+=") {\n";
    if (p.guard) {
      out+="      if (values[start+"+std::to_string(p.guard->capture)+"]"+
          p.guard->comparison+int_text(p.guard->value)+") {\n";
    }
    const auto &terms=p.result;
    if (!terms.empty()) {
      const auto operand=[&](const Term& t) {
        return t.capture ? "values[start+"+std::to_string(*t.capture)+"]" :
               int_text(t.value);
      };
      out+="      auto total=atto::forge::i64{"+operand(terms[0])+"};\n";
      for (std::size_t i=1;i<terms.size();++i) {
        const auto temp="sum"+std::to_string(i);
        out+="      auto "+temp+"=atto::forge::checked_add(total,"+operand(terms[i])+
             ");\n      if(!"+temp+"){std::fputs(\"E_OVERFLOW\\n\",stderr);return 70;}\n"
             "      total=*"+temp+";\n";
      }
      out+="      std::printf(\"%lld\\n\",static_cast<long long>(total));\n"
           "      return 0;\n";
    }
    if (p.guard) out+="      }\n";
    // Do NOT retry an alternative decomposition if the guard failed:
    // the pattern's first matching witness owns the sole guard attempt.
    out+="      std::printf(\"%lld\\n\",static_cast<long long>("+
         int_text(p.fallback)+"));\n      return 0;\n    }\n";
    out+="  }\n";
  }
  fallback();
  out+="}\n";
  return out;
}
[[nodiscard]] inline Compiled compile(std::string_view source) {
  Compiled result;
  // An over-budget source cannot be tokenized. Still classify an explicit
  // List guest request as a budget rejection, never fall back to an
  // unrelated scalar frontend or produce a partial guest artifact.
  if (source.size()>max_source) {
    const auto prefix=source.substr(0,max_source);
    result.candidate=prefix.find("List<int>")!=std::string_view::npos ||
                     prefix.find("List.of(")!=std::string_view::npos ||
                     (prefix.find("Tuple<")!=std::string_view::npos &&
                      prefix.find("Tuple.of(")!=std::string_view::npos);
    if (result.candidate) {
      result.error=Error::budget;
      result.offset=max_source;
    }
    return result;
  }
  result.candidate=is_candidate(source);
  if (!result.candidate) return result;
  const auto lexed=lex(source);
  if (lexed.error!=Error::none) {
    result.error=lexed.error;result.offset=lexed.offset;return result;
  }
  const auto parsed=Parser(lexed.tokens).parse();
  result.error=parsed.error;
  result.offset=parsed.offset;
  if (!parsed.ok()) return result;
  result.source=emit(parsed.program);
  if (result.source.size()>max_output) {
    result.source.clear();
    result.error=Error::budget;
  }
  return result;
}
} // namespace atto::forge::list_guest
