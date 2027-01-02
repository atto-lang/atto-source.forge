#include "compiler/source_utf8.hpp"
#include "compiler/with_source_gate.hpp"
#include "compiler/topic_publish_source_gate.hpp"
#include "compiler/frontend.hpp"
#include "compiler/project_root_resolver.hpp"
#include "compiler/source_input.hpp"
#include "compiler/module_names.hpp"
#include "compiler/quoted_source_syntax.hpp"
#include "compiler/raw_fence_v1.hpp"
#include "compiler/pipe_template_segments_v1.hpp"
#include "include/atto/portable_unicode_identifier.hpp"
#include "include/atto/decimal_i64.hpp"
#include "include/atto/primitive_spelling.hpp"
#include "include/atto/int_division.hpp"
#include <algorithm>
#include <charconv>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
namespace oresforge {
namespace {
// Numeric and whitespace grammar remains ASCII. Identifier admission
// uses the same portable scalar grammar as the verified scalar frontend.
constexpr bool ascii_space(unsigned char c) {
  return c==' ' || c=='\t' || c=='\n' || c=='\r' || c=='\v' || c=='\f';
}
constexpr bool ascii_digit(unsigned char c) { return c>='0' && c<='9'; }
bool identifier_part_at(std::string_view text, std::size_t offset) {
  auto scalar = atto::forge::scalar::unicode_at(text, offset);
  return scalar.width && atto::forge::scalar::portable_name_part(scalar.value);
}
enum class Kind { Word, Number, Quoted, Punct, End };
struct Token { Kind kind; std::string_view text; std::size_t offset; };

// This stage-0 subset admits pure i64 expressions and ordered scalar formal
// replacement. Inlining is NOT native ABI calls, reference rebinding, stack
// frames, arbitrary mutable locals, recursion, or dynamic dispatch.
struct Expr {
  enum class Tag { Constant, Parameter, Negative, Add, Sub, Mul, Call, StaticBranch };
  Tag tag;
  std::int64_t value = 0;
  std::string name;
  std::size_t offset = 0;
  std::vector<std::unique_ptr<Expr>> children;
  std::size_t depth = 1;
  // One exact formal label per source-order operand; empty is positional.
  std::vector<std::string> argument_labels;
};
using ExprPtr = std::unique_ptr<Expr>;
struct Function {
  std::vector<std::string> parameters;
  std::unordered_set<std::string> rebindable;
  std::vector<std::pair<std::string, ExprPtr>> assignments;
  ExprPtr body;
  std::string generic_parameter; // nonempty only for the checked identity slice
};

std::string project_unit(const std::filesystem::path& path) {
  if (std::filesystem::hard_link_count(path)!=1)
    throw std::runtime_error("project source must have one physical identity");
  const auto text=read_regular_source(path.string().c_str(),1024u*1024u,
                                      "source exceeds 1 MiB bootstrap limit");
  source::validate_utf8(text);
  source::reject_unlowered_topic_publish(text);
  return text;
}

class Parser {
 public:
  explicit Parser(std::string_view text,bool runtime_entry=false): source_(text),edits_(module_names::flatten(text)),runtime_entry_(runtime_entry) { next(); }
  // Only this constructor admits an import, and only as the first token.
  // Never concatenate the texts. Bind the validated function's AST directly.
  Parser(std::string_view text, const std::filesystem::path& root,
         const std::filesystem::path& entry)
      : source_(text), edits_(module_names::flatten(text)) {
    next(false,false,true);
    expect("import");
    expect("fnc");
    const auto name=identifier();
    if (name=="main") error("cannot import the entry point");
    expect("from");
    if (tok_.kind!=Kind::Quoted || tok_.text.size()<3 || tok_.text.front()=='`')
      error("expected a quoted local import path");
    const auto path=tok_.text.substr(1,tok_.text.size()-2);
    next();
    expect(";");
    if (tok_.text!="pub" && tok_.text!="fnc")
      error("expected scalar entry declarations after import");
    const auto dialect=entry.extension()==".atto" ? imports::SourceDialect::atto
                                                  : imports::SourceDialect::legacy_ores;
    const auto selected=path.starts_with("+/") ? imports::rooted_source(root,path,dialect)
                                               : imports::relative_source(entry,path,root);
    if (selected==entry) error("entry cannot import itself");
    const auto dependency=project_unit(selected);
    Parser imported(dependency);
    if (imported.tok_.text!="pub") error("import requires a public scalar function");
    imported.definition();
    if (imported.tok_.kind!=Kind::End || !imported.functions_.contains(name))
      error("expected exactly one matching exported scalar function");
    // No reverse calls into the entry or accidental name capture.
    std::vector<std::string> active;
    std::unordered_set<std::string> complete;
    imported.validate_calls(name,active,complete);
    functions_=std::move(imported.functions_);
  }
  // Closed scalar replacement: a fresh, nonescaping instance, no identity
  // observation, no constructor effects and one checked public getter.
  Program grouped_getter(bool value) {
    expect(value ? "struct" : "class");
    const auto owner = aggregate_identifier();
    if (owner.empty() || owner.front()<'A' || owner.front()>'Z')
      error("expected nominal owner");
    std::string field;
    if (value) {
      expect("as"); expect("pub"); field = aggregate_identifier();
      expect(":"); expect("int"); expect(";"); expect("end");
    } else expect(";");
    expect("impl");
    if (identifier()!=owner) error("unbound impl owner");
    expect("as"); expect("pub"); expect("mtd");
    const auto method = aggregate_identifier();
    if (method=="init" || method=="constructor" || method==field)
      error("invalid getter name");
    expect("("); expect(")"); expect(":"); expect("int"); expect("{"); expect("return");
    std::int64_t scalar = 0;
    if (value) { expect("self"); expect("."); expect(field); }
    else scalar = aggregate_integer();
    expect(";"); expect("}"); expect("end");
    expect("pub"); expect("fnc"); expect("main"); expect("("); expect(")");
    expect(":"); expect("int"); expect("{"); expect("val");
    const auto local = aggregate_identifier();
    expect("=");
    if (value) {
      expect(owner); expect("{"); expect(field); expect(":");
      scalar = aggregate_integer(); expect("}");
    } else { expect("new"); expect(owner); expect("("); expect(")"); }
    expect(";"); expect("return"); expect(local); expect("."); expect(method);
    expect("("); expect(")"); expect(";"); expect("}");
    if (tok_.kind!=Kind::End) error("unexpected declaration after grouped getter");
    const auto reduced = "pub fnc main(): int { return " + std::to_string(scalar) + "; }";
    return Parser(reduced).parse();
  }
#include "compiler/struct_values.inc"

  Program parse() {
    if (!runtime_entry_ && tok_.text=="declare") {
      next(true);
      return grouped_getter(false);
    }
    if (tok_.text=="constructor") return StructValues(*this).parse();
    if (tok_.text=="define") {
      Parser probe(source_);
      probe.next();
      const bool exported=probe.take("pub");
      if (probe.tok_.text=="constructor" || probe.tok_.text=="mtd")
        return StructValues(*this).parse();
      // A struct header alone is insufficient. Preserve ordinary diagnostics
      // for ungrouped declarations, including unsupported serde contracts.
      if (probe.take("struct") && probe.tok_.kind==Kind::Word) {
        probe.next();
        if (probe.tok_.text=="{" || probe.tok_.text=="<") return StructValues(*this).parse();
        const bool keyword=probe.take("as");
        if (keyword && (probe.tok_.text=="end" || probe.tok_.text=="int" || probe.tok_.text=="bool"))
          return StructValues(*this).parse();
        if (keyword && !runtime_entry_ && !exported && probe.take("pub") && probe.tok_.kind==Kind::Word) {
          probe.next();
          if (probe.take(":") && probe.take("int") && probe.take(";") &&
              probe.take("end") && probe.tok_.text=="impl") {
            next();
            return grouped_getter(true);
          }
        }
      }
    }
    // A file-scoped namespace is declaration metadata only; this stage-0
    // bootstrap does not gain imports, packages or actor state by admitting it.
    bool has_namespace = false;
    if (take("use")) {
      expect("namespace");
      (void)identifier();
      expect(";");
      has_namespace = true;
    }
    while (tok_.kind != Kind::End) {
      if (tok_.text=="use" || tok_.text=="namespace")
        error(has_namespace ? "FORGE_NAMESPACE_DUPLICATE: duplicate file header" :
              "FORGE_NAMESPACE_HEADER_ORDER: namespace must precede declarations");
      if (tok_.text=="export") { file_export(); continue; }
      definition();
    }
    if (!functions_.contains("main")) error("missing main function");
    if (!runtime_entry_ && !functions_.at("main").parameters.empty())
      error("main must have zero parameters");
    if (runtime_entry_ && functions_.at("main").parameters.size()>4)
      error("runtime entry parameter budget exceeded");
    // Validate all definitions, including unreachable ones. Memoized DFS is
    // linear in the call graph rather than exponential for diamond imports.
    std::unordered_set<std::string> complete;
    std::vector<std::string> checking;
    std::vector<std::string> names;
    names.reserve(functions_.size());
    for (const auto& entry : functions_) names.push_back(entry.first);
    std::sort(names.begin(),names.end());
    for (const auto& name : names)
      validate_calls(name,checking,complete);
    std::vector<std::string> active;
    const auto& main=functions_.at("main");
    std::unordered_map<std::string,int> bindings;
    if (runtime_entry_) {
      program_.parameter_count=main.parameters.size();
      for (std::size_t i=0; i<main.parameters.size(); ++i)
        bindings.emplace(main.parameters[i],add(Op::Parameter,
                                               static_cast<std::int64_t>(i)));
    }
    const int result=lower_body(main,bindings,active,0);
    add(Op::Return,0,result);
    verify(program_);
    return std::move(program_);
  }
 private:
  std::string_view source_;
  module_names::Edits edits_;
  bool runtime_entry_ = false;
  bool static_bool_ = false;
  std::unordered_map<std::string,std::int64_t> literal_int_locals_;
  std::unordered_map<std::string,bool> literal_bool_locals_;
  std::size_t at_=0;
  Token tok_{Kind::End,{},0};
  Program program_;
  std::unordered_map<std::string,Function> functions_;
  // Only literal immutable scalar fields in the current callable. No
  // aggregate object, escaping value or runtime descriptor is generated.
  struct AggregateMember {
    std::string name;
    bool is_bool;
    std::int64_t value;
  };
  struct Aggregate {
    std::string kind;
    std::vector<AggregateMember> members;
  };
  std::unordered_map<std::string,Aggregate> aggregate_types_;
  std::unordered_map<std::string,Aggregate> aggregate_locals_;
  std::size_t node_count_=0;
  std::size_t export_count_=0;
  static constexpr std::size_t kMaxExpressionDepth=128;
  static constexpr std::size_t kMaxCallDepth=64;
  static constexpr std::size_t kMaxInstructions=100000;
  static constexpr std::size_t kMaxNodes=100000;
  static void check_depth(std::size_t depth) {
    if (depth>kMaxExpressionDepth) throw std::runtime_error("expression nesting too deep");
  }
  [[noreturn]] void error(const char* s) const {
    throw std::runtime_error(std::string(s)+" at byte "+std::to_string(tok_.offset));
  }
  void next(bool class_header=false, bool after_shape=false, bool import_header=false) {
    const auto previousToken = tok_.text;
    while (at_<source_.size()) {
      const auto c=static_cast<unsigned char>(source_[at_]);
      if (ascii_space(c)) { ++at_; continue; }
      if (source_[at_]=='/' && at_+1<source_.size() && source_[at_+1]=='/') {
        at_+=2;
        while (at_<source_.size() && source_[at_]!='\n' && source_[at_]!='\r') ++at_;
        continue;
      }
      // Match Java/.NET's bounded nested block-comment treatment: enum
      // words inside comments are not source declarations or method slots.
      if (source_[at_]=='/' && at_+1<source_.size() && source_[at_+1]=='*') {
        const auto start=at_;
        at_+=2;
        std::size_t depth=1;
        while (depth) {
          if (at_==source_.size())
            throw std::runtime_error("unterminated block comment at byte "+
                                     std::to_string(start));
          if (at_+1<source_.size() && source_[at_]=='/' && source_[at_+1]=='*') {
            if (++depth>128)
              throw std::runtime_error("block comment nesting too deep at byte "+
                                       std::to_string(start));
            at_+=2;
          } else if (at_+1<source_.size() && source_[at_]=='*' && source_[at_+1]=='/') {
            --depth;
            at_+=2;
          } else ++at_;
        }
        continue;
      }
      break;
    }
    const auto start=at_;
    if (at_==source_.size()) { tok_={Kind::End,{},start}; return; }
    if (const auto edit=edits_.find(start); edit!=edits_.end()) {
      at_=edit->second.end;
      if (edit->second.name.empty()) return next(class_header,after_shape);
      tok_={Kind::Word,edit->second.name,start};
      return;
    }
    auto c=static_cast<unsigned char>(source_[at_]);
    // Admit raw fences only in narrow value-start contexts. Stage-0 cannot
    // lower String values, so never reinterpret an admitted raw fence as operators.
    if (c=='|' && (tok_.kind==Kind::End || tok_.text=="return" ||
        tok_.text=="=" || tok_.text==":=" || tok_.text=="(" || tok_.text==",")) {
      const auto raw=source_syntax::scan_raw_fence(source_,start);
      using Status=source_syntax::RawFenceStatus;
      if(raw.status==Status::limit)
        throw std::runtime_error("E_RAW_FENCE_LIMIT at byte "+std::to_string(start));
      if(raw.status==Status::unterminated)
        throw std::runtime_error("E_UNTERMINATED_RAW_STRING at byte "+std::to_string(start));
      if(raw.status==Status::accepted)
        throw std::runtime_error("STRING_BACKEND_UNSUPPORTED: raw fence requires typed String IR at byte "+std::to_string(start));
    }
    if (source_syntax::quote(static_cast<char>(c))) {
      at_=source_syntax::scan_quoted(source_,start);
      tok_={Kind::Quoted,source_.substr(start,at_-start),start};
      return;
    }
    if (c=='@' && atto::pipe_template_v1::has_opener(source_,start)) {
      atto::pipe_template_v1::Budget budget;
      (void)atto::pipe_template_v1::scan_segments(source_,start,0,budget,false);
      throw std::runtime_error("STRING_BACKEND_UNSUPPORTED: pipe template requires typed String IR at byte "+std::to_string(start));
    }
    if (c=='@')
      throw std::runtime_error("annotations require typed target validation and AOT lowering; unsupported in Forge stage-0 at byte "+
                               std::to_string(start));
    // Declaration separators are distinct lexical tokens. Do not
    // normalize U+2022 into an ownership transfer or an expression operator.
    if (source_.substr(at_,2)=="<-" || source_.substr(at_,3)=="\xE2\x80\xA2") {
      at_+=source_.substr(at_,2)=="<-" ? 2 : 3;
      tok_={Kind::Punct,source_.substr(start,at_-start),start}; return;
    }
    // Recognize canonical Unicode effect markers before identifier lexing.
    // Comments and quoted values have already been handled above.
    if (source_.substr(start,3)=="\xE2\xA7\x96" || source_.substr(start,3)=="\xE2\x88\x82")
      throw std::runtime_error("E_SUSPENDS_UNLOWERED: suspension requires checked continuation lowering at byte "+std::to_string(start));
    const auto scalar=atto::forge::scalar::unicode_at(source_,at_);
    if (scalar.width && atto::forge::scalar::portable_name_start(scalar.value)) {
      at_ += scalar.width;
      while (identifier_part_at(source_,at_))
        at_ += atto::forge::scalar::unicode_at(source_,at_).width;
      // Unsupported non-ASCII suffixes cannot be hidden by an earlier unknown-name diagnostic.
      if (at_<source_.size() && static_cast<unsigned char>(source_[at_])>=0x80 &&
          source_.substr(at_,3)!="\xE2\x80\xA2" &&
          !(static_bool_ && source_.substr(at_,2)=="¬"))
        error(source_.substr(at_,2)=="¬" ? "unexpected token: invalid character" : "invalid character");
      tok_={Kind::Word,atto::forge::resolve_type_word(source_.substr(start,at_-start),
            tok_.kind==Kind::Punct && tok_.text=="."),start};
      if (!after_shape && tok_.text=="with" && source_syntax::with_update_brace_follows(source_,at_))
        error("WITH_BACKEND_UNSUPPORTED: immutable with requires typed ownership, owned layout and checked drop lowering");
      if (tok_.text=="and" || tok_.text=="or" || tok_.text=="xor")
        error("reserved logical word; use typed symbolic operators");
      if (tok_.text=="unsafe") error("UNSAFE_BACKEND_UNSUPPORTED: unsafe requires checked effects and capability lowering");
      if (tok_.text=="critical")
        error("E_CRITICAL_UNLOWERED: critical requires scheduler-owned nonsuspending gate lowering");
      if (tok_.text=="suspends" || tok_.text=="susp" || tok_.text=="suspend")
        error("E_SUSPENDS_UNLOWERED: suspension requires checked continuation lowering");
      // Require whitespace after the complete contextual bang keyword.
      if ((tok_.text=="trap" || tok_.text=="throw" || tok_.text=="raise" ||
           tok_.text=="panic" || tok_.text=="copy" || tok_.text=="take" || tok_.text=="move" ||
           tok_.text=="borrow" || tok_.text=="share" || tok_.text=="pin" ||
           tok_.text=="drop" || tok_.text=="pipe" || tok_.text=="rpipe" ||
           tok_.text=="stop" || tok_.text=="expand") &&
          at_<source_.size() && source_[at_]=='!' &&
          source_.substr(at_,2)!="!=" &&
          !(source_.substr(at_,3)=="!eq" && (at_+3==source_.size() ||
             !identifier_part_at(source_,at_+3)))) {
        const auto after=at_+((tok_.text=="copy" && source_.substr(at_,2)=="!!") ? 2 : 1);
        if (after>=source_.size() || !ascii_space(static_cast<unsigned char>(source_[after])))
          error("E_BANG_KEYWORD_WHITESPACE: whitespace required after bang keyword");
      }
      // A contextual ownership operator requires the verb immediately next
      // to '!'. The stage-0 scalar IR has no ownership kind or runtime loan
      // authority; never reinterpret copy!/take!/borrow!/share! as a call.
      // The same guard catches 'mut borrow!' at the borrow token.
      if ((tok_.text=="copy" || tok_.text=="take" || tok_.text=="move" ||
           tok_.text=="borrow" || tok_.text=="share") &&
          at_<source_.size() && source_[at_]=='!' &&
          !(at_+1<source_.size() && source_[at_+1]=='=') &&
          !(source_.substr(at_,3)=="!eq" &&
              (at_+3==source_.size() ||
               !identifier_part_at(source_,at_+3))))
        error("OWNERSHIP_BANG_BACKEND_UNSUPPORTED: typed ownership and Forge native lowering required");
      if (tok_.text=="any" || tok_.text=="unknown" ||
          tok_.text=="Any" || tok_.text=="Unknown")
        error("any/unknown requires tagged opaque-value ABI and runtime type descriptors");
      // The bootstrap parser cannot resolve any Java/Graal import forms.
      // Reject with a stable diagnostic rather than emitting an unrelated
      // scalar result from a source that depends on external modules.
      if (!import_header && tok_.text=="import") error("source imports require verified module graph lowering");
      if (tok_.text=="operator") error("user-defined operator overloading is forbidden");
      // Scalar bootstrap lacks nominal enum declarations and compiler-owned
      // prebound virtual method slots. Never attempt arity-only fallback.
      if (tok_.text=="enum") error("nominal enum overloads require compiler-bound dispatch");
      // Match must never be interpreted as an ordinary scalar name or
      // silently ignored by unreachable helper inlining.
      if (tok_.text=="match")
        error("MATCH_DEFAULT_BACKEND_UNSUPPORTED: typed match requires pattern CFG, exhaustiveness and checked fallback lowering");
      if (tok_.text=="ifnot" || tok_.text=="unless")
        error("IFNOT_UNLESS_BACKEND_UNSUPPORTED: typed Boolean CFG and branch-merge lowering required in scalar lane");
      if (tok_.text=="gen" || tok_.text=="generator")
        error("generator declarations require iterator-frame and continuation lowering");
      // Fail closed on named language features before the scalar grammar
      // gives a misleading generic syntax error (or ever learns to skip them).
      // These require typed method dispatch and ownership-checked closure IR.
      if (tok_.text=="abstract")
        error("private abstract hooks require typed native vtables and superclass-only dispatch");
      if (tok_.text=="actor" && previousToken=="virtual")
        error("VIRTUAL_ACTOR_BACKEND_UNSUPPORTED: logical key and activation fencing required");
      if (tok_.text=="actor" && previousToken=="serial")
        error("SERIAL_ACTOR_BACKEND_UNSUPPORTED: Forge lacks source serial actor lowering");
      if (tok_.text=="actor" && previousToken=="http")
        error("HTTP_ACTOR_BACKEND_UNSUPPORTED: Forge lacks source HTTP actor admission and physical-turn shutdown lowering");
      if ((tok_.text=="class" || tok_.text=="struct") && previousToken=="inverted")
        error("inverted struct/class requires one-level typed SoA and ownership lowering");
      if ((!class_header && tok_.text=="class") || tok_.text=="actor" || tok_.text=="isoactor")
        error("class/actor methods require typed native lowering");
      if (tok_.text=="InvertedArray")
        error("inverted collection requires typed owned SoA columns and generation-checked row lowering");
      if (tok_.text=="lex" || tok_.text=="nlex")
        error("lexical captures require checked closure lowering");
      if (tok_.text=="cpu" || tok_.text=="gpu" || tok_.text=="quantum" || tok_.text=="nb")
        error("execution region requires verified CPU/GPU Task lowering; unsupported execution domain: typed effect graph required; no implicit CPU fallback");
      if (tok_.text=="task") {
        auto look=at_;
        while (look<source_.size() &&
               ascii_space(static_cast<unsigned char>(source_[look]))) ++look;
        if (look<source_.size() && source_[look]=='{')
          error("execution task requires scheduler-aware Future/continuation lowering; no implicit inline execution");
      }
      return;
    }
    if (ascii_digit(c)) {
      ++at_;
      while (at_<source_.size() &&
        (ascii_digit(static_cast<unsigned char>(source_[at_])) || source_[at_]=='_')) ++at_;
      if (!atto::forge::source_decimal_digits(source_.substr(start,at_-start)))
        throw std::runtime_error("E_DECIMAL_SEPARATOR: invalid or oversized integer token at byte "+
                                 std::to_string(start));
      // Forge is a checked i64 bootstrap: do not lex 1.25 or 1e10 as
      // integer tokens followed by unrelated punctuation/identifiers.
      bool unsupported_real = false;
      if (at_+1<source_.size() && source_[at_]=='.' &&
          ascii_digit(static_cast<unsigned char>(source_[at_+1])))
        unsupported_real=true;
      if (at_+1<source_.size() &&
          (source_[at_]=='e' || source_[at_]=='E') &&
          (ascii_digit(static_cast<unsigned char>(source_[at_+1])) ||
           ((source_[at_+1]=='+' || source_[at_+1]=='-') &&
            at_+2<source_.size() &&
            ascii_digit(static_cast<unsigned char>(source_[at_+2])))))
        unsupported_real=true;
      if (at_<source_.size() && source_[at_]=='d' &&
          (at_+1==source_.size() ||
           !identifier_part_at(source_,at_+1)))
        unsupported_real=true;
      if (unsupported_real)
        throw std::runtime_error("floating-point/decimal literal requires typed "
                                 "numeric lowering at byte "+std::to_string(start));
      tok_={Kind::Number,source_.substr(start,at_-start),start}; return;
    }
    // Recognize the contiguous operator, but defer execution until named
    // callable and tagged value lowering are actually implemented.
    if (source_[at_]=='|' && at_+1<source_.size() && source_[at_+1]=='>') {
      at_+=2;
      tok_={Kind::Punct,source_.substr(start,2),start}; return;
    }
    if (static_bool_ && (source_.substr(at_,2)=="¬" || source_.substr(at_,2)=="&&" || source_.substr(at_,2)=="||")) {
      at_+=2; tok_={Kind::Punct,source_.substr(start,2),start}; return;
    }
    if (static_bool_ && c=='!') {
      ++at_; tok_={Kind::Punct,source_.substr(start,1),start}; return;
    }
    // Plain |args| closures are unsupported just like lex/nlex closures.
    if (c=='|')
      throw std::runtime_error("lexical captures require checked closure lowering at byte "+
                               std::to_string(start));
    if (source_[at_]=='-' && at_+1<source_.size() && source_[at_+1]=='>') {
      at_+=2; tok_={Kind::Punct,source_.substr(start,2),start}; return;
    }
    if (source_.substr(at_,3)=="...")
      error("tuple-v2 explicit spread requires single-evaluation checked lowering");
    // Canonical AttoLang uses named Integer.rem/mod/pow APIs and a
    // statement-position caret return alias. Integer ^^ requires a
    // checked bitwise IR operation; reject it before artifact emission.
    if (c=='~') {
      // Distinguish retired collection factories from structural matching.
      const auto rest=source_.substr(at_+1);
      for (std::string_view kind: {"tuple","map","entry","pair","array","list","vector","record","set"}) {
        if (!rest.starts_with(kind)) continue;
        auto after=kind.size();
        while (after<rest.size() && ascii_space(static_cast<unsigned char>(rest[after]))) ++after;
        if (after<rest.size() && rest[after]=='(')
          throw std::runtime_error("TILDE_AGGREGATE_BACKEND_UNSUPPORTED: E_COLLECTION_FACTORY_REMOVED: use Type.of(...) at byte "+std::to_string(start));
      }
      throw std::runtime_error("TILDE_AGGREGATE_BACKEND_UNSUPPORTED: Map/Record needs typed aggregate AST, ownership and atomic constructor lowering at byte "+
                               std::to_string(start));
    }
    if (c=='%')
      throw std::runtime_error("legacy % operator is removed; use Integer.rem/mod at byte "+
                               std::to_string(start));
    if (source_.substr(at_,2)=="^^")
      throw std::runtime_error("FORGE_XOR_BACKEND_UNSUPPORTED: integer ^^ requires native bitwise lowering at byte "+
                               std::to_string(start));
    // Dot is recognized for precise unsupported namespace diagnostics only.
    if (std::string_view("()+-*/{}[];:,?^.<>=").find(static_cast<char>(c)) ==
        std::string_view::npos) error("invalid character");
    ++at_;
    tok_={Kind::Punct,source_.substr(start,1),start};
  }
  bool take(std::string_view value) {
    if (tok_.text!=value) return false;
    next(); return true;
  }
  void expect(std::string_view value) {
    if (!take(value)) error("unexpected token");
  }
  std::string identifier() {
    if (tok_.kind!=Kind::Word) error("expected identifier");
    if (tok_.text=="true" || tok_.text=="false")
      error("typed bool lowering unavailable; no implicit bool-to-int conversion");
    if (tok_.text=="guard")
      error("GUARD_BACKEND_UNSUPPORTED: guard is reserved until checked CFG and ownership lowering");
    if (tok_.text=="bool" || atto::forge::sized_primitive_name(tok_.text))
      error("reserved primitive type name");
    std::string name(tok_.text);
    next(); return name;
  }
  ExprPtr node(Expr::Tag tag, std::vector<ExprPtr> children={},
               std::int64_t value=0, std::string name={},
               std::size_t offset=0) {
    if (++node_count_>kMaxNodes) error("expression AST budget exceeded");
    std::size_t depth=1;
    for (const auto& child : children) {
      depth=std::max(depth,child->depth+1);
    }
    check_depth(depth);
    auto e=std::make_unique<Expr>();
    e->tag=tag; e->children=std::move(children); e->value=value;
    e->name=std::move(name); e->depth=depth; e->offset=offset;
    return e;
  }
  ExprPtr binary(Expr::Tag op,ExprPtr a,ExprPtr b) {
    std::vector<ExprPtr> v;
    v.push_back(std::move(a));
    v.push_back(std::move(b));
    return node(op,std::move(v));
  }
  static bool aggregate_wrapper(std::string_view name) {
    return name=="Record" || name=="Tuple" || name=="struct";
  }
  static bool reserved_aggregate_name(std::string_view name) {
    for (const std::string_view word : {
      "infer","Record","Tuple","struct","record","tuple","int","bool","string",
      "float","void","null","self","true","false","String","Bool","Integer",
      "boolean","Any","Unknown","Object","Error","Symbol","Array","List","Vector",
      "Slice","FixedArray","FixedList","Map","OrderedMap","Set","Pair","Entry",
      "Option","Result","Future","Channel","ActorId","ActorKind","ActorRef",
      "Mutex","MutexGuard","SharedMutex","Generator","AsyncGenerator","Iterator",
      "AsyncIterator","Fnc","Function","const","val","let","return","fnc","routine",
      "pub","define","type","module","class","actor","new","if","else","end",
      "i8","i16","i32","i64","u8","u16","u32","u64","f32","f64","uint",
      "decimal","bigint","guard","main",
      "unsafe","sync","task","pipe","rpipe","def","namespace","contract","conforms",
      "interface","trait","types","typeof","abstract","extends","implements","impl",
      "import","from","as","using","pure","async","suspends","generator","yield","nlex",
      "begin","super","static","private","mut","then","elif","elseif","fi","do","done",
      "while","for","of","loop","block","break","continue","switch","match","maybe",
      "matches","over","default","try","catch","finally","throw","raise","panic",
      "recover","trap","defer","persistent","durable","isoactor","shared","untrusted",
      "spawn","stop","rt","await","nb","cb","select","readch","writech","eq","neq","is",
      "obj","arr","cpu","gpu","quantum","Pointer","ActorMail","ReadLoan","WriteLoan",
      "Atomic","AtomicRef","AtomicBool","AtomicInt","AtomicLong","AtomicI8","AtomicI16",
      "AtomicI32","AtomicI64","AtomicU8","AtomicU16","AtomicU32","AtomicU64",
      "Arc","Weak","Box","Rc","RwLock","RwLockReadGuard","RwLockWriteGuard","UnsafeCell"}) {
      if (name==word) return true;
    }
    return false;
  }
  std::string aggregate_identifier() {
    const auto n=identifier();
    if (n.size()>128 || reserved_aggregate_name(n))
      error("E_TYPE_NAME: reserved or oversized aggregate identifier");
    return n;
  }
  static const AggregateMember* aggregate_member(const Aggregate& aggregate,
                                                  std::string_view name) {
    for (const auto& field: aggregate.members)
      if (field.name==name) return &field;
    return nullptr;
  }
  static bool same_aggregate_shape(const Aggregate& a,const Aggregate& b) {
    if (a.kind!=b.kind || a.members.size()!=b.members.size()) return false;
    for (const auto& field:a.members) {
      const auto* other=aggregate_member(b,field.name);
      if (!other || field.is_bool!=other->is_bool) return false;
    }
    return true;
  }
  std::string number_digits() const {
    const auto digits=atto::forge::source_decimal_digits(tok_.text);
    if (!digits) throw std::runtime_error("E_DECIMAL_SEPARATOR: invalid integer token at byte "+
                                          std::to_string(tok_.offset));
    return *digits;
  }
  std::int64_t aggregate_integer() {
    const bool negative=take("-");
    if (tok_.kind!=Kind::Number || tok_.text.size()>64)
      error("E_TYPE_INFER_AMBIGUOUS: scalar aggregate requires literal bool or int");
    std::string digits=negative ? "-" : "";
    digits.append(number_digits());
    std::int64_t value=0;
    const auto parsed=std::from_chars(digits.data(),digits.data()+digits.size(),value);
    if (parsed.ec!=std::errc{} || parsed.ptr!=digits.data()+digits.size())
      error("invalid aggregate i64");
    next();
    return value;
  }
  void aggregate_binding(const Function& fn) {
    expect("const");
    if (!aggregate_wrapper(tok_.text))
      error("E_NAMED_AGGREGATE_PROFILE: only closed aggregate const bindings are admitted");
    Aggregate aggregate{std::string(tok_.text),{}};
    next();
    std::string alias;
    bool introduce=false;
    const Aggregate* expected=nullptr;
    if (take("<")) {
      introduce=take("infer");
      alias=aggregate_identifier();
      expect(">");
      const auto it=aggregate_types_.find(alias);
      if (introduce && it!=aggregate_types_.end())
        error("E_DUPLICATE_TYPE: aggregate alias already declared");
      if (!introduce) {
        if (it==aggregate_types_.end()) error("E_UNKNOWN_TYPE: missing aggregate alias");
        expected=&it->second;
        if (expected->kind!=aggregate.kind) error("E_AGGREGATE_KIND: incompatible aggregate alias");
      }
    }
    const auto local=aggregate_identifier();
    if (aggregate_locals_.contains(local) ||
        std::find(fn.parameters.begin(),fn.parameters.end(),local)!=fn.parameters.end())
      error("duplicate aggregate local");
    if (aggregate_locals_.size()>=64) error("aggregate local budget exceeded");
    expect("=");
    const auto close=aggregate.kind=="struct" ? "}" : ")";
    expect(aggregate.kind=="struct" ? "{" : "(");
    do {
      if (aggregate.members.size()>=64) error("aggregate field budget exceeded");
      const auto field=aggregate.kind=="Tuple" ? std::to_string(aggregate.members.size()) : aggregate_identifier();
      if (aggregate.kind!="Tuple") expect(aggregate.kind=="struct" ? ":" : "=");
      if (aggregate_member(aggregate,field)) error("E_DUPLICATE_FIELD: duplicate aggregate field");
      const bool is_bool=tok_.text=="true" || tok_.text=="false";
      std::int64_t value=0;
      if (is_bool) { value=tok_.text=="true" ? 1 : 0; next(); }
      else value=aggregate_integer();
      aggregate.members.push_back({field,is_bool,value});
    } while (take(","));
    expect(close);
    expect(";");
    if (expected && !same_aggregate_shape(aggregate,*expected))
      error("E_TYPE_MISMATCH: closed aggregate shape differs");
    if (introduce) aggregate_types_.emplace(alias,aggregate);
    aggregate_locals_.emplace(local,std::move(aggregate));
  }
  ExprPtr aggregate_projection(const Aggregate& aggregate) {
    std::string key;
    if (aggregate.kind=="Tuple") {
      expect("[");
      if (tok_.kind!=Kind::Number) error("tuple projection requires constant index");
      std::uint64_t index=0;
      const auto digits=number_digits();
      const auto parsed=std::from_chars(digits.data(),digits.data()+digits.size(),index);
      if (parsed.ec!=std::errc{} || parsed.ptr!=digits.data()+digits.size())
        error("invalid tuple index");
      key=std::to_string(index);
      next();
      expect("]");
    } else {
      expect(".");
      key=aggregate_identifier();
    }
    const auto* field=aggregate_member(aggregate,key);
    if (!field) error("E_NO_FIELD: unknown aggregate field or slot");
    if (field->is_bool) error("aggregate bool cannot be used as int");
    return node(Expr::Tag::Constant,{},field->value);
  }
  // Only the existing process entrypoint is supported. A source export
  // cannot mint a new native ABI, runtime entrypoint or package authority.
  void file_export() {
    if (runtime_entry_) error("EXPORT_RUNTIME_ENTRY_UNSUPPORTED: source exports cannot grant actor entry authority");
    if (++export_count_ > 128) error("EXPORT_SOURCE_LIMIT: too many directives");
    expect("export");
    expect("pub");
    if (take("[")) {
      expect("pkg"); expect("]");
      error("EXPORT_PACKAGE_LINKER_UNSUPPORTED: package identity requires a checked linker");
    }
    if (tok_.text=="class" || tok_.text=="actor" || tok_.text=="module")
      error("EXPORT_KIND_UNSUPPORTED: scalar entrypoint only");
    (void)take("fnc");
    if (tok_.text!="main") error("EXPORT_TARGET_UNSUPPORTED: scalar main only");
    expect("main"); expect(";");
  }
  bool bool_lead() const {
    return tok_.text=="true" || tok_.text=="false" || tok_.text=="¬" ||
           tok_.text=="!" || literal_bool_locals_.contains(std::string(tok_.text));
  }
  bool static_predicate_ahead() {
    const auto saved=tok_; const auto saved_at=at_; const bool saved_mode=static_bool_;
    static_bool_=true;
    bool found=false;
    try {
      for(std::size_t i=0;i<kMaxExpressionDepth && tok_.text=="(";++i) next();
      found=bool_lead();
    } catch(...) { tok_=saved; at_=saved_at; static_bool_=saved_mode; throw; }
    tok_=saved; at_=saved_at; static_bool_=saved_mode;
    return found;
  }
  bool predicate_atom(std::size_t depth) {
    check_depth(depth);
    if (++node_count_>kMaxNodes) error("expression AST budget exceeded");
    if(take("¬") || take("!")) return !predicate_atom(depth+1);
    if(take("(")) { const bool v=predicate_or(depth+1); expect(")"); return v; }
    if(take("true")) return true;
    if(take("false")) return false;
    if(const auto it=literal_bool_locals_.find(std::string(tok_.text));it!=literal_bool_locals_.end()) {
      const bool v=it->second; next(); return v;
    }
    error("expected typed bool expression");
  }
  bool predicate_and(std::size_t depth) {
    bool v=predicate_atom(depth+1);
    while(take("&&")) {const bool rhs=predicate_atom(depth+1); v=v&&rhs;}
    return v;
  }
  bool predicate_or(std::size_t depth) {
    bool v=predicate_and(depth+1);
    while(take("||")) {const bool rhs=predicate_and(depth+1); v=v||rhs;}
    if(tok_.text=="¬" || tok_.text=="!") error("unexpected token: invalid character in infix position");
    return v;
  }
  void literal_binding(const Function& fn) {
    expect("val");
    static_bool_=true;
    const bool is_bool=take("bool");
    if(!is_bool) (void)take("int");
    const auto name=identifier();
    if(reserved_aggregate_name(name) || literal_int_locals_.contains(name) ||
       literal_bool_locals_.contains(name) || aggregate_locals_.contains(name) ||
       std::find(fn.parameters.begin(),fn.parameters.end(),name)!=fn.parameters.end())
      error("invalid or duplicate literal local");
    if(literal_int_locals_.size()+literal_bool_locals_.size()>=64) error("literal local budget exceeded");
    expect("=");
    if(is_bool) {
      const bool v=predicate_or(0);
      static_bool_=false;
      expect(";");
      literal_bool_locals_.emplace(name,v);
    } else {
      static_bool_=false;
      // Only signed integer literals in this closed bootstrap slice.
      const bool negative=take("-");
      if(!negative) (void)take("+");
      if(tok_.kind!=Kind::Number) error("expected integer literal for closed val");
      const auto digits=(negative?std::string("-"):std::string())+number_digits();
      std::int64_t v=0;
      const auto parsed=std::from_chars(digits.data(),digits.data()+digits.size(),v);
      if(parsed.ec!=std::errc{} || parsed.ptr!=digits.data()+digits.size()) error("invalid i64");
      next(); expect(";");
      literal_int_locals_.emplace(name,v);
    }
  }
  void definition() {
    bool defined=false, public_=false;
    while (tok_.text=="define" || tok_.text=="pub") {
      if (take("define")) { if (defined) error("duplicate define"); defined=true; }
      else if (take("pub")) { if (public_) error("duplicate pub"); public_=true; }
    }
    if (tok_.text=="trap") error("Option/Result/trap requires verified tagged-sum lowering");
    if (tok_.text=="async") error("ASYNC_BACKEND_UNSUPPORTED: async/Future requires scheduler-aware continuation lowering");
    if (tok_.text=="shared" || tok_.text=="untrusted" || tok_.text=="tcp" ||
        tok_.text=="websocket" || tok_.text=="unary" || tok_.text=="stream" ||
        tok_.text=="transform" || tok_.text=="pipe")
      error("class/actor methods require typed native lowering");
    if (tok_.text=="state") {
      next();
      if (tok_.text=="container" || tok_.text=="on")
        error("STATE_CONTAINER_BACKEND_UNSUPPORTED: protected heap region and critical guard lowering required");
      error("unexpected declaration after state");
    }
    if (tok_.text=="virtual") {
      next();
      if (tok_.text=="actor")
        error("VIRTUAL_ACTOR_BACKEND_UNSUPPORTED: logical key and activation fencing required");
      error("unexpected declaration after virtual");
    }
    // Native Forge has a scalar-only stage-0 source compiler. HTTP actor
    // request/message lifetime policy and physical shutdown cannot be
    // approximated by its host mailbox or generic actor lowering.
    if (tok_.text=="http")
      error("HTTP_ACTOR_BACKEND_UNSUPPORTED: Forge lacks source HTTP actor admission and physical-turn shutdown lowering");
    if (take("serial")) {
      if (tok_.text=="http")
        error("HTTP_ACTOR_BACKEND_UNSUPPORTED: Forge lacks source HTTP actor admission and physical-turn shutdown lowering");
      error("SERIAL_ACTOR_BACKEND_UNSUPPORTED: Forge lacks source serial actor lowering");
    }
    // An explicitly inverted declaration is a nominal row-layout request,
    // never a scalar function. The Stage-0 frontend must reject it before
    // parsing a subsequent unrelated function or emitting native code.
    if (tok_.text=="inverted")
      error("inverted struct/class requires one-level typed SoA and ownership lowering");
    // The stage-0 scalar frontend cannot lower nominal ModelGraphs.
    // `model` remains contextual; `fnc model()` is still valid.
    if (tok_.text=="model")
      error("MODEL_LOWERING_UNSUPPORTED: Forge requires typed nominal ModelGraph lowering");
    const bool marked=take("fnc") || take("routine");
    const bool wrapped=take("<");
    const bool prefix=wrapped || tok_.text=="int";
    if (prefix) {
      expect("int");
      if (wrapped) expect(">");
      const bool separator=take("<-") || take("•");
      if (!wrapped && !separator) error("bare return-first header requires a separator");
    } else if (!marked) {
      error("expected fnc/routine or scalar return-first callable");
    }
    const std::string name=identifier();
    if (name=="init") error("init lifecycle requires once-only reachable initialization lowering");
    if (name=="int" || name=="fnc" || name=="return")
      error("reserved function name");
    Function fn;
    if (take("<")) {
      if (prefix || !marked || public_ || name=="main" || name=="init" || functions_.size()>=64)
        error("E_GENERIC_UNSUPPORTED: private root identity profile required");
      fn.generic_parameter=identifier();
      if (fn.generic_parameter==name || fn.generic_parameter=="_" ||
          fn.generic_parameter.size()>128 || reserved_aggregate_name(fn.generic_parameter))
        error("E_GENERIC_BINDER: invalid type binder");
      expect(">"); expect("(");
      const std::string first=identifier();
      std::string parameter;
      if (take(":")) { parameter=first; expect(fn.generic_parameter); }
      else { if(first!=fn.generic_parameter) error("E_GENERIC_BINDER: expected type parameter"); parameter=identifier(); }
      if(parameter==name || parameter==fn.generic_parameter || parameter=="_" ||
         parameter.size()>128 || reserved_aggregate_name(parameter))
        error("E_GENERIC_BINDER: invalid value binder");
      fn.parameters.push_back(parameter);
      expect(")"); if(!take(":")) expect("->"); expect(fn.generic_parameter);
      expect("{"); expect("return"); expect(parameter); expect(";"); expect("}");
      fn.body=node(Expr::Tag::Parameter,{},0,parameter);
      if(functions_.contains(name)) error("duplicate function");
      functions_.emplace(name,std::move(fn));
      return;
    }
    expect("(");
    if (tok_.text!=")") {
      do {
        if (tok_.text=="tuple" || tok_.text=="structural" || tok_.text=="(")
          error("tuple-v2 parameter requires typed ownership/ABI lowering");
        // Both canonical type-first and legacy name-colon-type scalar
        // parameters use the same checked ABI and duplicate-name rules.
        bool rebind=false;
        bool contextual_name=false;
        if (take("rebind")) {
          if (tok_.text==":") contextual_name=true;
          else rebind=true;
        }
        const bool type_first=!contextual_name && take("int");
        if (type_first && tok_.text=="?")
          error("E_OPTION_TYPE_ABI_UNSUPPORTED: required Option<int> formal needs tagged argument ABI");
        const std::string parameter=contextual_name ? "rebind" : identifier();
        if (rebind && !type_first && parameter=="rebind" && tok_.text!=":")
          error("E_SYNTAX: duplicate rebind marker");
        if (tok_.text=="?")
          error("E_OPTIONAL_FORMAL_ABI_UNSUPPORTED: omittable formal requires checked omission/default ABI");
        if (parameter=="int" || parameter=="fnc" || parameter=="return" ||
            std::find(fn.parameters.begin(),fn.parameters.end(),parameter)!=fn.parameters.end())
          error("invalid or duplicate parameter");
        if (!type_first) { expect(":"); expect("int"); }
        if (tok_.text=="?") error("E_OPTION_TYPE_ABI_UNSUPPORTED: required Option<int> formal needs tagged argument ABI");
        if (tok_.text=="=") error("E_PARAMETER_DEFAULT_REQUIRES_NAME_QUESTION: defaults require omittable name-level '?'");
        if (rebind) fn.rebindable.insert(parameter);
        fn.parameters.push_back(parameter);
        if (fn.parameters.size()>64) error("too many parameters");
        if (!take(",")) break;
      } while (true);
    }
    expect(")");
    if (prefix) {
      if (tok_.text==":" || tok_.text=="->") error("duplicate callable result annotation");
    } else {
      if (!take(":")) expect("->");
      if (tok_.text=="Option" || tok_.text=="Result")
        error("Option/Result/trap requires verified tagged-sum lowering");
      if (tok_.text=="tuple" || tok_.text=="structural" || tok_.text=="(")
        error("tuple-v2 return requires typed ABI lowering");
      expect("int");
    }
    // Forge stage-0 still emits a single expression return. A double-colon
    // body cannot be interpreted as a braced function or a punctuation typo:
    // it needs ordered lexical locals, explicit return types and region-safe
    // closure lowering before any guest execution can be admitted.
    if (tok_.text==":" && source_.substr(tok_.offset,2)=="::")
      error("FORGE_COMMA_BODY_UNSUPPORTED: typed comma body requires checked lexical lowering");
    expect("{");
    aggregate_types_.clear();
    aggregate_locals_.clear();
    literal_int_locals_.clear(); literal_bool_locals_.clear();
    while (tok_.text=="const") aggregate_binding(fn);
    while (tok_.text=="val" && !runtime_entry_ && fn.parameters.empty() && name=="main") literal_binding(fn);
    if(tok_.text=="int" || tok_.text=="let" || tok_.text=="mut")
      error("E_LOCALS_UNSUPPORTED: local binding ownership lowering is not implemented in scalar IR");
    // rebind grants permission; set is the only assignment operation here.
    // Keep all RHS computations ordered, including overwritten results.
    while (tok_.text=="set" || (tok_.kind==Kind::Word &&
           std::find(fn.parameters.begin(),fn.parameters.end(),tok_.text)!=fn.parameters.end())) {
      if (!take("set") || tok_.text=="=")
        error("E_EXPLICIT_REBIND: use set name <- value");
      const auto parameter=identifier();
      if (!fn.rebindable.contains(parameter))
        error("E_IMMUTABLE_REBIND: fixed or unknown parameter");
      if (fn.assignments.size()>=64) error("parameter assignment budget exceeded");
      if (!take("<-")) expect("=");
      auto rhs=expression(0);
      expect(";");
      fn.assignments.emplace_back(parameter,std::move(rhs));
    }
    if (tok_.text=="guard")
      error("GUARD_BACKEND_UNSUPPORTED: early-exit CFG and ownership lowering required");
    if (tok_.text=="if") {
      static_bool_=!runtime_entry_ && name=="main" && fn.parameters.empty();
      expect("if");
      // Only the closed stage-0 entry has static predicate admission.
      // Runtime parameter-dependent conditions belong to the typed CFG lane.
      if(runtime_entry_ || name!="main" || !fn.parameters.empty())
        error("FORGE_STATIC_CONDITION_ONLY: closed stage-0 main required");
      bool condition=false;
      if(static_predicate_ahead()) condition=predicate_or(0);
      else {
        auto lhs=factor(1);
        if(lhs->tag!=Expr::Tag::Constant)
          error("FORGE_STATIC_CONDITION_ONLY: integer literal required");
        const bool less=take("<");
        if(!less) expect(">");
        auto rhs=factor(1);
        if(rhs->tag!=Expr::Tag::Constant)
          error("FORGE_STATIC_CONDITION_ONLY: integer literal required");
        condition=less?lhs->value<rhs->value:lhs->value>rhs->value;
      }
      static_bool_=false;
      if(!take("then")) expect("do");
      expect("return");
      auto yes=expression(0);
      expect(";");
      ExprPtr no;
      if(take("else")){
        expect("return");
        no=expression(0);
        expect(";");
        expect("fi");
      }else{
        expect("fi");
        expect("return");
        no=expression(0);
        expect(";");
      }
      std::vector<ExprPtr> arms;
      arms.push_back(std::move(yes));
      arms.push_back(std::move(no));
      // Both children are visited by validate_calls before lowering.
      fn.body=node(Expr::Tag::StaticBranch,std::move(arms),condition?1:0);
    }else{
      if (!take("^")) expect("return");
      if(!runtime_entry_ && name=="main" && fn.parameters.empty() && tok_.text=="(" && static_predicate_ahead()) {
        static_bool_=true;
        const bool condition=predicate_or(0);
        static_bool_=false;
        expect("?");
        std::vector<ExprPtr> arms;
        arms.push_back(expression(0)); expect(":"); arms.push_back(expression(0));
        fn.body=node(Expr::Tag::StaticBranch,std::move(arms),condition?1:0);
      } else fn.body=expression(0);
      if (tok_.text=="^") error("single caret is only a return statement; integer XOR uses ^^");
      expect(";");
    }
    expect("}");
    aggregate_types_.clear();
    aggregate_locals_.clear();
    literal_int_locals_.clear(); literal_bool_locals_.clear();
    if (functions_.contains(name)) error("duplicate function");
    functions_.emplace(name,std::move(fn));
  }
  ExprPtr expression(std::size_t depth) {
    check_depth(depth);
    auto a=term(depth+1);
    while (tok_.text=="+" || tok_.text=="-") {
      bool plus=tok_.text=="+";
      next();
      a=binary(plus?Expr::Tag::Add:Expr::Tag::Sub,
               std::move(a),term(depth+1));
    }
    if (tok_.text=="?")
      error("ternary expression requires bool typing and CFG branch-merge lowering");
    if (tok_.text=="|>")
      error("value pipeline requires named callable lowering; unsupported in Forge i64 bootstrap");
    return a;
  }
  ExprPtr term(std::size_t depth) {
    check_depth(depth);
    auto a=factor(depth+1);
    while (tok_.text=="*" || tok_.text=="/") {
      if (tok_.text=="/")
        error(atto::forge::int_division_error);
      next();
      a=binary(Expr::Tag::Mul,std::move(a),factor(depth+1));
    }
    return a;
  }
  // Forge stage-0 has no owning tuple layout yet. Admit only an immediate
  // projection of a bounded, pure i64-literal tuple, with no runtime tuple allocation.
  // Canonical Tuple.of(...) only. Tilde is reserved for structural typing.
  ExprPtr tuple_literal_projection(std::size_t depth) {
    check_depth(depth);
    expect("(");
    std::vector<std::int64_t> values;
    if (tok_.text!=")") {
      while (true) {
        if (values.size()>=32) error("E_TUPLE_ARITY: maximum 32 literal elements");
        std::string literal;
        if (tok_.text=="-" || tok_.text=="+") {
          if (tok_.text=="-") literal="-";
          next();
        }
        if (tok_.kind!=Kind::Number)
          error("E_TUPLE_LITERAL_ONLY: no effects, loans or dynamic operands");
        literal+=number_digits();
        std::int64_t value=0;
        const auto result=std::from_chars(literal.data(),literal.data()+literal.size(),value);
        if (result.ec!=std::errc{} || result.ptr!=literal.data()+literal.size())
          error("E_TUPLE_RANGE: checked signed-i64 literal required");
        values.push_back(value);
        next();
        if (!take(",")) break;
      }
    }
    expect(")");
    if (!take("["))
      error("E_TUPLE_ESCAPE_UNSUPPORTED: owning tuple layout not implemented");
    if (tok_.kind!=Kind::Number)
      error("E_TUPLE_INDEX: constant nonnegative slot required");
    unsigned int slot=0;
    const auto digits=number_digits();
    const auto idx=std::from_chars(digits.data(),digits.data()+digits.size(),slot);
    if (idx.ec!=std::errc{} || idx.ptr!=digits.data()+digits.size())
      error("E_TUPLE_INDEX: constant bounded slot required");
    next();
    expect("]");
    if (slot>=values.size())
      error("E_TUPLE_BOUNDS: constant projection outside tuple");
    return node(Expr::Tag::Constant,{},values[slot]);
  }
  ExprPtr factor(std::size_t depth) {
    check_depth(depth);
    if (tok_.text=="trap" || tok_.text=="Some" || tok_.text=="None" || tok_.text=="Ok" || tok_.text=="Err")
      error("Option/Result/trap requires verified tagged-sum lowering");
    if (tok_.kind==Kind::Quoted)
      error("STRING_BACKEND_UNSUPPORTED: quoted strings and template interpolation require typed String IR/native lowering");
    if (tok_.text=="spawn")
      error("E_SPAWN_OPTIONS_UNSUPPORTED: actor spawn requires typed initialization, resource admission and runtime lowering");
    if (tok_.text=="rt") {
      next();
      const std::string operation(tok_.text);
      if (operation=="ref" || operation=="unref" || operation=="deref" || operation=="raw")
        error("pointer-style runtime operation is not valid Oreslang source; use explicit ownership operations");
      if (operation=="borrow") {
        next();
        if (tok_.text=="mut")
          error("runtime ownership operation requires typed lowering in Forge"); // compatible legacy order
        error("runtime ownership operation requires typed lowering in Forge");
      }
      if (operation=="mut") {
        next();
        if (tok_.text=="share")
          error("native rt mut share requires verified SharedMutex<T> capability, guarded lowering and allocation-domain proof; refusing unsynchronized alias");
        if (tok_.text!="borrow")
          error("'rt mut' only supports borrowing; use 'rt mut borrow value'");
        error("runtime ownership operation requires typed lowering in Forge");
      }
      error("runtime ownership operation requires typed lowering in Forge");
    }
    if (take("-")) {
      if (tok_.kind==Kind::Number && number_digits()=="9223372036854775808") {
        next();
        return node(Expr::Tag::Constant,{},std::numeric_limits<std::int64_t>::min());
      }
      std::vector<ExprPtr> v;
      v.push_back(factor(depth+1));
      return node(Expr::Tag::Negative,std::move(v));
    }
    if (take("+")) return factor(depth+1);
    if (take("(")) {
      auto e=expression(depth+1); expect(")"); return e;
    }
    if (tok_.kind==Kind::Number) {
      std::int64_t n=0;
      const auto digits=number_digits();
      const char* begin=digits.data();
      const auto parsed=std::from_chars(begin,begin+digits.size(),n);
      if (parsed.ec!=std::errc{} || parsed.ptr!=begin+digits.size())
        error("invalid i64");
      next(); return node(Expr::Tag::Constant,{},n);
    }
    if (tok_.kind==Kind::Word) {
      const std::size_t offset=tok_.offset;
      if (tok_.text=="match" || tok_.text=="switch")
        error("expected integer");
      const std::string name=identifier();
      if(literal_bool_locals_.contains(name)) error("typed bool cannot be used as int");
      if(const auto local=literal_int_locals_.find(name);local!=literal_int_locals_.end()) {
        if(tok_.text=="(") error("literal local is not callable");
        return node(Expr::Tag::Constant,{},local->second);
      }
      if (const auto it=aggregate_locals_.find(name); it!=aggregate_locals_.end())
        return aggregate_projection(it->second);
      if (name=="Tuple" && take(".")) {
        if (!take("of")) error("E_AGGREGATE_FACTORY_UNSUPPORTED: only Tuple.of projection available");
        return tuple_literal_projection(depth+1);
      }
      if (tok_.text==".") {
        if (name=="Integer") {
          next();
          if (tok_.text=="div_trunc")
            error("E_INT_DIV_TRUNC_UNSUPPORTED: Integer.div_trunc requires typed arithmetic error lowering in this scalar subset");
          error("unsupported Integer operation in this scalar subset");
        }
        for (std::string_view collection: {"Map","Entry","Pair","Array","List","Vector","Record","Set"})
          if (name==collection)
            error("E_AGGREGATE_FACTORY_UNSUPPORTED: typed ownership and collection IR required");
      }
      // The Forge scalar interpreter/JIT has no ETS table authority or pg
      // ActorGroup/mailbox integration. Reject explicit namespace access
      // instead of accepting it as an unbound scalar variable.
      if ((name=="ets" || name=="pg") && tok_.text==".")
        error("Forge ETS/pg guest APIs require authenticated isolate, table and mailbox lowering");
      const auto found=functions_.find(name);
      const bool generic=found!=functions_.end()&&!found->second.generic_parameter.empty();
      if(take("<")){
        if(!generic) error("E_GENERIC_BINDER: expected earlier generic identity");
        if(tok_.text!="int"){
          const auto label=identifier();
          expect("=");
          if(label!=found->second.generic_parameter) error("E_GENERIC_BINDER: unknown generic name");
        }
        expect("int"); expect(">");
        if(tok_.text!="(") error("E_GENERIC_BINDER: expected call");
      }
      if (!take("(")) return node(Expr::Tag::Parameter,{},0,name,offset);
      std::vector<ExprPtr> args;
      std::vector<std::string> labels;
      bool named_seen=false;
      if (tok_.text!=")") {
        do {
          std::string label;
          if (tok_.kind==Kind::Word) {
            // Use the real lexer for lookahead (including bounded comments).
            const auto saved=tok_; const auto saved_at=at_;
            const std::string candidate(tok_.text);
            next();
            if (take(":") || take("=")) {
              if (tok_.text=="=") error("Pair or malformed label requires typed lowering");
              if (generic && candidate!=found->second.parameters[0])
                error("E_GENERIC_BINDER: unknown value label");
              label=candidate;
              named_seen=true;
            } else { tok_=saved; at_=saved_at; }
          }
          if (label.empty() && named_seen)
            error("positional argument after named argument");
          labels.push_back(std::move(label));
          args.push_back(expression(depth+1));
          if (args.size()>64) error("too many call arguments");
          if (!take(",")) break;
        } while (true);
      }
      expect(")");
      auto call=node(Expr::Tag::Call,std::move(args),0,name,offset);
      call->argument_labels=std::move(labels);
      return call;
    }
    error("expected integer");
  }
  int add(Op op,std::int64_t value=0,int a=-1,int b=-1) {
    if (program_.instructions.size()>=kMaxInstructions)
      error("too many instructions");
    const int idx=static_cast<int>(program_.instructions.size());
    program_.instructions.push_back({op,value,a,b}); return idx;
  }
  // Formal binding is signature-driven and exact-case. Runtime labels are
  // never overload selectors, inferred generic arguments or optional values.
  std::vector<std::size_t> bind_call_arguments(const Expr& call,
                                               const Function& fn) const {
    if (call.children.size()!=fn.parameters.size())
      throw std::runtime_error("function arity mismatch: "+call.name);
    if (call.argument_labels.size()!=call.children.size())
      throw std::runtime_error("invalid call label inventory");
    std::vector<std::size_t> slots;
    slots.reserve(call.children.size());
    std::vector<bool> assigned(fn.parameters.size(),false);
    std::size_t positional_count=0;
    bool named_seen=false;
    for (const auto& label : call.argument_labels) {
      std::size_t slot=0;
      if (label.empty()) {
        if (named_seen)
          throw std::runtime_error("positional argument after named argument");
        slot=positional_count++;
      } else {
        named_seen=true;
        const auto it=std::find(fn.parameters.begin(),fn.parameters.end(),label);
        if (it==fn.parameters.end())
          throw std::runtime_error("unknown named argument: "+label);
        slot=static_cast<std::size_t>(it-fn.parameters.begin());
      }
      if (slot>=assigned.size() || assigned[slot])
        throw std::runtime_error("duplicate named argument or positional collision: "+call.name);
      assigned[slot]=true;
      slots.push_back(slot);
    }
    // Arity and duplicate checks guarantee the slots are a permutation.
    return slots;
  }
  void walk_calls(const Expr& e,const Function& owner,
                  std::vector<std::string>& active,
                  std::unordered_set<std::string>& complete) const {
    if (e.tag==Expr::Tag::Parameter &&
        std::find(owner.parameters.begin(),owner.parameters.end(),e.name)==
        owner.parameters.end())
      throw std::runtime_error("expected integer at byte "+std::to_string(e.offset)+": unbound identifier");
    if (e.tag==Expr::Tag::Call) {
      auto found=functions_.find(e.name);
      if (found==functions_.end())
        throw std::runtime_error("unknown function: "+e.name+" at byte "+std::to_string(e.offset));
      if (!found->second.generic_parameter.empty() &&
          std::find(owner.parameters.begin(),owner.parameters.end(),e.name)!=owner.parameters.end())
        throw std::runtime_error("E_GENERIC_BINDER: local shadows generic callable");
      (void)bind_call_arguments(e,found->second);
      validate_calls(e.name,active,complete);
    }
    for (const auto& child:e.children)
      walk_calls(*child,owner,active,complete);
  }
  void validate_calls(const std::string& name,
                      std::vector<std::string>& active,
                      std::unordered_set<std::string>& complete) const {
    if (std::find(active.begin(),active.end(),name)!=active.end())
      throw std::runtime_error("recursive calls not supported: "+name);
    if (complete.contains(name)) return;
    if (active.size()>=kMaxCallDepth)
      throw std::runtime_error("function call depth exceeded");
    active.push_back(name);
    const auto& fn=functions_.at(name);
    for (const auto& assignment:fn.assignments)
      walk_calls(*assignment.second,fn,active,complete);
    walk_calls(*fn.body,fn,active,complete);
    active.pop_back();
    complete.insert(name);
  }
  int lower_body(const Function& fn,std::unordered_map<std::string,int>& env,
                 std::vector<std::string>& active,std::size_t call_depth) {
    for (const auto& assignment:fn.assignments) {
      const int next_value=lower(*assignment.second,env,active,call_depth);
      env.at(assignment.first)=next_value;
    }
    return lower(*fn.body,env,active,call_depth);
  }
  int lower(const Expr& e,const std::unordered_map<std::string,int>& env,
            std::vector<std::string>& active,std::size_t call_depth) {
    if (call_depth>kMaxCallDepth)
      throw std::runtime_error("function call depth exceeded");
    switch (e.tag) {
      case Expr::Tag::StaticBranch:
        // Both branches validated; only the selected branch is emitted.
        return lower(*e.children.at(e.value?0:1),env,active,call_depth);
      case Expr::Tag::Constant: return add(Op::Constant,e.value);
      case Expr::Tag::Parameter: {
        auto found=env.find(e.name);
        if (found==env.end()) error("expected integer");
        return found->second;
      }
      case Expr::Tag::Negative: {
        const int zero=add(Op::Constant,0);
        const int x=lower(*e.children.at(0),env,active,call_depth);
        return add(Op::Sub,0,zero,x);
      }
      case Expr::Tag::Add: case Expr::Tag::Sub: case Expr::Tag::Mul: {
        const int a=lower(*e.children.at(0),env,active,call_depth);
        const int b=lower(*e.children.at(1),env,active,call_depth);
        const Op op=e.tag==Expr::Tag::Add?Op::Add:
                    e.tag==Expr::Tag::Sub?Op::Sub:Op::Mul;
        return add(op,0,a,b);
      }
      case Expr::Tag::Call: {
        auto found=functions_.find(e.name);
        if (found==functions_.end()) throw std::runtime_error("unknown function: "+e.name+" at byte "+std::to_string(e.offset));
        const auto& fn=found->second;
        const auto slots=bind_call_arguments(e,fn);
        if (std::find(active.begin(),active.end(),e.name)!=active.end())
          throw std::runtime_error("recursive calls not supported: "+e.name);
        if (call_depth>=kMaxCallDepth)
          throw std::runtime_error("function call depth exceeded");
        // Preserve lexical evaluation order independently of formal order.
        std::vector<int> values(fn.parameters.size(),-1);
        for (std::size_t i=0; i<e.children.size(); ++i)
          values[slots[i]]=lower(*e.children[i],env,active,call_depth);
        std::unordered_map<std::string,int> bound;
        for (std::size_t i=0; i<fn.parameters.size(); ++i)
          bound.emplace(fn.parameters[i],values[i]);
        active.push_back(e.name);
        const int result=lower_body(fn,bound,active,call_depth+1);
        active.pop_back();
        return result;
      }
    }
    throw std::runtime_error("unknown expression tag");
  }
};
}
Program parse_source(std::string_view source) {
  if (source.size() > 1024 * 1024) throw std::runtime_error("source exceeds 1 MiB bootstrap limit");
  oresforge::source::validate_utf8(source);
  oresforge::source::reject_unlowered_topic_publish(source);
  return Parser(source).parse();
}
Program parse_project_source(const char* manifest_dir, std::string_view entry) {
  if (!entry.ends_with(".atto") && !entry.ends_with(".ores"))
    throw std::invalid_argument("expected explicit .atto or legacy .ores entry");
  const auto root=imports::verified_root(manifest_dir);
  const auto owner=imports::rooted_source(root,entry,imports::SourceDialect::atto);
  const auto text=project_unit(owner);
  return Parser(text,root,owner).parse();
}
Program parse_runtime_source(std::string_view source) {
  if (source.size() > 1024 * 1024)
    throw std::runtime_error("source exceeds 1 MiB bootstrap limit");
  oresforge::source::validate_utf8(source);
  oresforge::source::reject_unlowered_topic_publish(source);
  return Parser(source,true).parse();
}

IncrementalSession::IncrementalSession(std::size_t budget) : budget_(budget) {
  if (budget>max_budget_) throw std::invalid_argument("E_INCREMENTAL_BUDGET: maximum 4 MiB");
}

std::size_t IncrementalSession::retained_bytes() const {
  if (!prior_) return 0;
  return prior_->source.size()+prior_->program.instructions.size()*sizeof(Instruction)+prior_->assembly.size();
}

IncrementalBuild IncrementalSession::build(std::string_view source, Arch arch, bool cold) {
  // Only exact source from a successful generation may bypass parsing.
  const bool exact=!cold && prior_ && prior_->source==source;
  if (exact && prior_->arch==arch) return {prior_->assembly,true};
  if (!exact) ++frontend_runs_;
  auto program=exact ? prior_->program : parse_runtime_source(source);
  const bool reuse_asm=!cold && prior_ && prior_->arch==arch &&
      prior_->program==program;
  auto assembly=reuse_asm ? prior_->assembly : emit_runtime_asm(program,arch);
  // Account retained payload without overflowing intermediate arithmetic.
  const auto budget=budget_;
  if (source.size()<=budget &&
      program.instructions.size()<=(budget-source.size())/sizeof(Instruction) &&
      assembly.size()<=budget-source.size()-program.instructions.size()*sizeof(Instruction)) {
    Entry next{std::string(source),std::move(program),arch,assembly};
    prior_=std::move(next);
  } else prior_.reset();
  return {std::move(assembly),reuse_asm};
}
}
