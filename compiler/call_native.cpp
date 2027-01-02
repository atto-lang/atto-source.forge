#include <set>
#include "compiler/source_utf8.hpp"
#include "include/atto/portable_unicode_identifier.hpp"
#include "include/atto/primitive_spelling.hpp"
#include "include/atto/int_division.hpp"
#include "compiler/with_source_gate.hpp"
#include "compiler/topic_publish_source_gate.hpp"
#include "compiler/call_native.hpp"
#include "compiler/module_names.hpp"
#include "compiler/wrapper_graph.hpp"
#include "compiler/trap_option_status.hpp"
#include "compiler/call_native_stack_envelope.hpp"
#include <algorithm>
#include <bit>
#include <charconv>
#include <cstdint>
#include <limits>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace oresforge::calls {
namespace {
constexpr std::size_t kMaxSource = 1024u * 1024u;
constexpr std::size_t kMaxFunctions = 64;
constexpr std::size_t kMaxNodes = 4096;
constexpr std::size_t kMaxNodesPerFunction = 256;
constexpr std::size_t kMaxChainOperands = 64;
// A 64-alternative balanced equality tree needs 255 nodes before its subject
// and lazy result arms. Keep the ordinary source budget unchanged.
constexpr std::size_t kMaxMatcherNodesPerFunction = 512;
constexpr std::size_t kMaxDepth = 128;
constexpr std::size_t kMaxStackDepth = 128;
constexpr std::size_t kEntryArgs = 4;
constexpr std::size_t kReceiverChoices = 8;
constexpr std::size_t kInternalArgs = 8;
constexpr std::size_t kMaxEvalSteps = 200000;
using atto::forge::scalar::unicode_at;
using atto::forge::scalar::portable_name_start;
using atto::forge::scalar::portable_name_part;
bool name_start(std::string_view s) {
  const auto u=unicode_at(s,0);
  return u.width!=0 && portable_name_start(u.value);
}
bool name_part_at(std::string_view s,std::size_t offset) {
  const auto u=unicode_at(s,offset);
  return u.width!=0 && portable_name_part(u.value);
}
bool digit(char c) { return c >= '0' && c <= '9'; }
bool space(char c) { return c == ' ' || c == '\r' || c == '\n' || c == '\t' || c == '\v' || c == '\f'; }
struct Token { std::string_view text; std::size_t offset=0; };

// Predicate types are statically derived from verified opcode identity.
// Scalar payloads, typed variants, and ordinary effects remain distinct.
bool boolean_kind(Kind k) {
  return k==Kind::BoolConditionalReturn || k==Kind::BoolParameter || k==Kind::BoolIf || k==Kind::BoolCall || k==Kind::Boolean || k==Kind::Not || k==Kind::And || k==Kind::AndChain || k==Kind::Or || k==Kind::BooleanXor ||
         k==Kind::Less || k==Kind::LessEqual || k==Kind::Greater ||
         k==Kind::GreaterEqual || k==Kind::Equal || k==Kind::NotEqual;
}
bool bool_formal(const Function& f,std::size_t i) {
  return !f.boolean_parameters.empty() && f.boolean_parameters.at(i);
}
bool execution_domain_word(std::string_view s) {
  return s=="cpu" || s=="gpu" || s=="quantum" || s=="nb";
}
bool reserved_predicate_word(std::string_view s) {
  return s=="true" || s=="false" || s=="ifnot" || s=="unless" ||
         s=="eq" || s=="neq" || s=="fi" || s=="guard" || s=="end" ||
         s=="trap" || s=="trap!" || s=="Result" || s=="Error" || s=="val" ||
         s=="Option" || s=="Some" || s=="None" || s=="Ok" || s=="Err" ||
         s=="match" || s=="over" || s=="on";
}

// This binding computation is host-only; guest code projects evaluated slots.
std::size_t actual_count(const Node& node) {
  if(node.children.size()>kInternalArgs || node.trailing_immediates.size()>kInternalArgs ||
     node.trailing_immediates.size()>kInternalArgs-node.children.size())
    throw std::runtime_error("call argument budget exceeded");
  return node.children.size()+node.trailing_immediates.size();
}
std::vector<std::size_t> bind_call_slots(const Node& node,const Function& target) {
  if(!node.trailing_immediates.empty() && !node.actual_labels.empty())
    throw std::runtime_error("compact call literals require positional actuals");
  if(actual_count(node)!=target.parameters.size())throw std::runtime_error("function arity mismatch");
  if(node.actual_labels.empty())return {};
  const auto count=node.children.size();
  if(count>kInternalArgs||node.actual_labels.size()!=count)throw std::runtime_error("invalid named actual metadata");
  std::vector<std::size_t> plan(count,count);
  bool named=false;
  for(std::size_t i=0;i<count;++i) {
    const auto& name=node.actual_labels[i];
    std::size_t formal=i;
    if(name.empty()) {
      if(named)throw std::runtime_error("positional argument cannot follow named argument");
    } else {
      named=true;
      const auto found=std::find(target.parameters.begin(),target.parameters.end(),name);
      if(name=="_"||found==target.parameters.end())throw std::runtime_error("unknown named argument");
      formal=static_cast<std::size_t>(found-target.parameters.begin());
    }
    if(plan[formal]!=count)throw std::runtime_error("duplicate argument binding");
    plan[formal]=i;
  }
  if(!named||std::find(plan.begin(),plan.end(),count)!=plan.end())throw std::runtime_error("incomplete named argument plan");
  return plan;
}
std::size_t source_for_formal(const Node& node,std::size_t formal) {
  return node.formal_sources.empty()?formal:node.formal_sources.at(formal);
}
class Parser {
 public:
  explicit Parser(std::string_view text,bool compact=false) : text_(text), edits_(oresforge::module_names::flatten(text)), compact_chains_(compact) { next(); }
  Module parse(bool index_root=false,bool cfg_versions=false) {
    retain_index_names_=index_root;
    index_cfg_versions_=cfg_versions;
    out_of_line_=has_out_of_line_method();
    if (!index_root && !compact_chains_ && !out_of_line_ && token_.text=="define" &&
        (peek_next()=="class" || peek_next()=="interface"))
      direct_class();
    bool has_namespace=false;
    if(take("use")) {
      if(index_root) fail("index profile does not retain namespace identity");
      expect("namespace"); (void)identifier(); expect(";");
      has_namespace=true;
    }
    if(token_.text=="const" && peek_next()=="Pattern") {
      if(index_root) fail("index profile does not retain Pattern descriptor identity");
      matcher_profile_=true;
      while(token_.text=="const") read_pattern_constant();
    }
    while (!token_.text.empty()) {
      if(token_.text=="use" || token_.text=="namespace")
        fail(has_namespace?"FORGE_NAMESPACE_DUPLICATE: duplicate file header":
             "FORGE_NAMESPACE_HEADER_ORDER: namespace must precede declarations");
      if (!index_root && !compact_chains_ && !matcher_profile_ && !has_namespace && !out_of_line_ &&
          token_.text=="define" && peek_next()=="class") {
        if (names_.contains("main")) fail("duplicate main");
        direct_class();
      } else definition();
    }
    for (std::size_t i=0; i<module_.functions.size(); ++i) {
      if (module_.functions[i].name=="main") module_.entry=static_cast<int>(i);
    }
    if (module_.entry<0) fail("missing main function");
    for (const auto& owner:class_uses_)
      if (!classes_.contains(owner)) fail("unknown class");
    for (const auto& owner:classes_)
      if (names_.contains(owner)) fail("duplicate class or function name");
    // Resolve every function, including unused ones. No partially linked IR.
    for (auto& fn:module_.functions) {
      for (auto& node:fn.nodes) {
        if (node.kind != Kind::Call && node.kind != Kind::ResultCall && node.kind != Kind::OptionCall && node.kind != Kind::BoolCall) continue;
        const auto found=names_.find(node.name);
        if (found==names_.end()) fail(out_of_line_ && !owner_of(node.name).empty()?"unknown-method":"unknown function");
        node.callee=found->second;
        // A method without `pub` is private to the methods of its own class.
        if (out_of_line_ && !owner_of(node.name).empty() && owner_of(node.name)!=owner_of(fn.name) &&
            !module_.functions.at(static_cast<std::size_t>(node.callee)).source_public)
          fail("private-access");
        node.formal_sources=bind_call_slots(node,module_.functions.at(static_cast<std::size_t>(node.callee)));
        if(!node.actual_labels.empty() && std::find(fn.parameters.begin(),fn.parameters.end(),node.name)!=fn.parameters.end())
          fail("named callable target shadowed by parameter");
      }
    }
    for (auto& fn:module_.functions) for (auto& node:fn.nodes) {
      if (node.kind!=Kind::Trap) continue;
      auto& operand=fn.nodes.at(static_cast<std::size_t>(node.children.at(0)));
      if (operand.kind==Kind::Call &&
          module_.functions.at(static_cast<std::size_t>(operand.callee)).returns_scalar_result)
        operand.kind=Kind::ResultCall;
    }
    // Check all source value regions before emission, including dead arms.
    // The callable subset has a closed call graph. Retain source writes
    // explicitly because SSA lowering turns them into ordinary BindInt nodes.
    std::set<int> checked;
    while (!value_calls_.empty()) {
      const auto symbol=*value_calls_.begin();
      value_calls_.erase(value_calls_.begin());
      auto target=names_.find(symbol);
      if(target==names_.end() || writes_.contains(symbol))
        fail("E_IF_EFFECT: unresolved or mutating conditional callee");
      if(!checked.insert(target->second).second) continue;
      for(const auto& node:module_.functions.at(static_cast<std::size_t>(target->second)).nodes)
        if(node.callee>=0) value_calls_.insert(node.name);
    }
    verify(module_);
    return std::move(module_);
  }
 private:
  std::string_view text_;
  module_names::Edits edits_;
  bool compact_chains_=false;
  bool retain_index_names_=false;
  bool index_cfg_versions_=false;
  std::size_t at_=0;
  Token token_;
  Module module_;
  std::map<std::string,int> names_;
  std::set<std::string> value_calls_, writes_;
  // Out-of-line `mtd (X self) name(...)` profile. A class here has no fields,
  // so an instance carries no data: `X.name` is an ordinary function and a
  // receiver local is erased. Programs without such a method keep the closed
  // class profile below, unchanged.
  bool out_of_line_=false;
  std::set<std::string> classes_, class_uses_;
  std::map<std::string,std::string,std::less<>> receivers_;
  static std::string_view owner_of(std::string_view symbol) {
    const auto dot=symbol.find('.');
    return dot==std::string_view::npos?std::string_view{}:symbol.substr(0,dot);
  }
  // `mtd ( ... ) name (`. An in-class method that happens to be called `mtd`
  // has no name after its parameter list, and is not one of these.
  bool has_out_of_line_method() {
    if (text_.find("mtd")==std::string_view::npos) return false;
    const auto save_at=at_;
    const auto save_token=token_;
    bool found=false;
    try {
      while (!found && !token_.text.empty()) {
        if (!take("mtd") || !take("(")) { if (token_.text!="mtd") next(); continue; }
        while (!token_.text.empty() && token_.text!=")" && token_.text!="(" && token_.text!="{") next();
        found=take(")") && name_start(token_.text) && peek_next()=="(";
      }
    } catch (const std::runtime_error&) {
      // The declaration parser reports the same token at its own position.
    }
    at_=save_at;
    token_=save_token;
    return found;
  }
  std::string class_name() {
    const auto id=identifier();
    if (id.size()>128) fail("class identifier budget exceeded");
    for (const auto* word:{"int","bool","void","self","mut","main","new","class","fnc","mtd",
                           "routine","define","pub","as","return","if","then","else","Integer","Xor"})
      if (id==word) fail("reserved class profile identifier");
    return id;
  }
  // `define class X as end`.
  void nominal_class() {
    expect("class");
    const auto owner=class_name();
    expect("as");
    if (token_.text!="end")
      fail("E_MTD_CLASS_PROFILE: a class with out-of-line methods cannot declare fields or in-class methods here");
    expect("end");
    if (classes_.size()>=kMaxFunctions) fail("class budget exceeded");
    if (!classes_.insert(owner).second) fail("duplicate class");
  }
  // `(X self)` or `(self: X)`; yields the class name.
  std::string method_receiver() {
    expect("(");
    if (token_.text=="mut") fail("E_MTD_CLASS_PROFILE: a class without fields has nothing to change through mut self");
    std::string owner;
    if (take("self")) { expect(":"); owner=class_name(); }
    else { owner=class_name(); expect("self"); }
    expect(")");
    class_uses_.insert(owner);
    return owner;
  }
  // After `val`, `const` or `let`: `name = new X();` or `X name = new X();`.
  bool receiver_follows() {
    if (!out_of_line_ || !name_start(token_.text)) return false;
    const auto save_at=at_;
    const auto save_token=token_;
    next();
    if (token_.text!="=") next();
    const bool found=take("=") && token_.text=="new";
    at_=save_at;
    token_=save_token;
    return found;
  }
  std::string receiver_local() {
    std::string declared;
    if (peek_next()!="=") declared=class_name();
    const auto name=identifier();
    if (name=="_" || name=="self" || name=="int" || name=="bool" || name=="Integer" || name=="Xor" ||
        receivers_.contains(name) || int_locals_.contains(name) ||
        std::find(current_->parameters.begin(),current_->parameters.end(),name)!=current_->parameters.end())
      fail("invalid or duplicate receiver local");
    expect("="); expect("new");
    const auto owner=class_name();
    if (!declared.empty() && declared!=owner) fail("receiver type mismatch");
    expect("("); expect(")"); expect(";");
    class_uses_.insert(owner);
    receivers_.emplace(name,owner);
    return name;
  }
  void check_value_calls(std::size_t start) {
    for(auto i=start;i<current_->nodes.size();++i) {
      const auto& node=current_->nodes[i];
      if(node.kind==Kind::Call || node.kind==Kind::BoolCall ||
         node.kind==Kind::ResultCall || node.kind==Kind::OptionCall)
        value_calls_.insert(node.name);
    }
  }
  bool matcher_profile_=false;
  struct MatcherDescriptor { bool array; std::vector<std::vector<std::int64_t>> elements; };
  std::map<std::string,MatcherDescriptor> matcher_constants_;
  std::size_t node_count_=0;
  Function* current_=nullptr;
  std::string local_name_;
  int local_source_=-1;
  // Boolean bindings use canonical 0/1 storage; source reads reconstruct a
  // typed predicate, never an implicit Boolean-to-integer conversion.
  struct IntBinding { int source; bool writable; bool boolean=false; };
  std::map<std::string,IntBinding,std::less<>> int_locals_;
  std::vector<std::pair<std::string,int>> payload_bindings_;

  [[noreturn]] void fail(const char* message) const {
    throw std::runtime_error(std::string(message)+" at byte "+std::to_string(token_.offset));
  }
  // Closed scalar class profile. One root, parent-first classes, no aliases or escapes.
  // Field values precede explicit arguments in declaration order. Each write
  // replaces just one field binding, preserving prior state for other receivers.
  void direct_class() {
    auto name = [&]() {
      auto id = identifier();
      if (id.size()>128) fail("class identifier budget exceeded");
      for (const auto* word : {"Box","class","define","as","let","mut","self",
              "pub","fnc","main","return","new","int","void","bool","const",
              "static","actor","if","then","else","for","while","method",
              "extends","implements","interface","private","final","abstract","override","sealed"})
        if (id==word) fail("reserved class profile identifier");
      return id;
    };
    auto function = [&](const std::string& symbol) {
      if (module_.functions.size()>=kMaxFunctions) fail("function count budget exceeded");
      names_.emplace(symbol,static_cast<int>(module_.functions.size()));
      module_.functions.push_back({symbol,{},{}});
      current_=&module_.functions.back();
    };
    struct Slot {
      std::string symbol;
      bool visible;
      // The contract describes receiver access, never a concrete field offset.
      bool mutating;
      std::optional<std::size_t> write_index;
    };
    using Table=std::map<std::string,std::map<std::size_t,Slot>>;
    // Interface slots describe integer queries and mutating void commands.
    // Keep them distinct from allocation targets and concrete method bodies.
    std::map<std::string,Table> interfaces;
    std::size_t requirements=0;
    expect("define");
    while (take("interface")) {
      const auto id=name();
      if (interfaces.size()>=kMaxFunctions) fail("interface budget exceeded");
      if (!interfaces.try_emplace(id).second) fail("duplicate interface");
      expect("as");
      while (!take("end")) {
        if (++requirements>kMaxFunctions) fail("interface slot budget exceeded");
        take("pub");
        const auto member=name();
        expect("(");
        const bool writes=take("mut");
        if (writes) { expect("self"); expect(")"); expect("("); }
        std::set<std::string> params;
        if (!take(")")) {
          do {
            if (params.size()>=kInternalArgs) fail("method parameter budget exceeded");
            expect("int");
            if (!params.insert(name()).second) fail("duplicate parameter");
          } while (take(","));
          expect(")");
        }
        expect(":"); expect(writes?"void":"int"); expect(";");
        if (!interfaces.at(id)[member].emplace(params.size(),Slot{"",true,writes,std::nullopt}).second)
          fail("duplicate-slot");
      }
      expect("define");
    }
    std::map<std::string,std::set<std::string>> contracts;
    auto implements=[&](const std::string& id) {
      if (interfaces.contains(id)) fail("duplicate nominal type");
      auto& entries=contracts[id];
      if (take("implements")) {
        do {
          const auto contract=name();
          if (!interfaces.contains(contract)) fail("unknown interface");
          if (!entries.insert(contract).second) fail("duplicate implements");
        } while (take(","));
      }
    };
    auto check_contracts=[&](const std::string& id,const Table& effective) {
      for (const auto& contract : contracts.at(id))
        for (const auto& [member,slots] : interfaces.at(contract))
          for (const auto& requirement : slots) {
            const auto family=effective.find(member);
            if (family==effective.end() || !family->second.contains(requirement.first))
              fail("missing interface slot");
            const auto& impl=family->second.at(requirement.first);
            if (!impl.visible || impl.mutating!=requirement.second.mutating)
              fail("incompatible interface slot");
          }
    };
    expect("class");
    const auto owner=name();
    implements(owner);
    expect("as");
    std::map<std::string,std::size_t> fields;
    std::vector<std::int64_t> initial;
    std::vector<std::string> formals;
    while (take("let")) {
      expect("int");
      if (fields.size()>=kInternalArgs) fail("class field budget exceeded");
      const auto field=name();
      if (!fields.emplace(field,initial.size()).second) fail("duplicate field");
      formals.push_back("self."+field);
      expect("=");
      initial.push_back(matcher_literal());
      expect(";");
    }
    auto field_ref = [&](std::string_view receiver) {
      expect(receiver); expect(".");
      const auto found=fields.find(name());
      if (found==fields.end()) fail("unknown field");
      return found->second;
    };
    struct Pending { std::size_t function, node; std::string name; std::size_t arity; };
    std::vector<Pending> pending;
    auto methods = [&](const std::string& declaring, bool derived) {
      Table families;
      while (!take("end")) {
        const bool visible=take("pub");
        const auto member=name();
        if (fields.contains(member)) fail("field-method collision");
        expect("(");
        const bool explicit_mut=take("mut");
        const bool written=explicit_mut || token_.text=="self" || token_.text=="this";
        const std::string_view receiver=written && take("this") ? "this" : "self";
        if (written) {
          if (receiver=="self") expect("self");
          if (!take(",")) { expect(")"); expect("("); }
          else if (token_.text==")") fail("missing receiver parameter");
        }
        std::vector<std::string> params;
        if (!take(")")) {
          do {
            if (params.size()+fields.size()>=kInternalArgs) fail("method parameter budget exceeded");
            expect("int");
            auto param=name();
            if (param==receiver || std::find(params.begin(),params.end(),param)!=params.end())
              fail("duplicate parameter");
            params.push_back(param);
          } while (take(","));
          expect(")");
        }
        expect(":");
        const bool returns_void=take("void");
        if (!returns_void) expect("int");
        expect("{");
        // The closed writer body is exactly one field assignment and return.
        // An omitted receiver can write. Explicit (self) promises no writes.
        const bool writes=returns_void && (token_.text=="set" || token_.text==receiver);
        if (returns_void && !writes) fail("expected receiver field assignment");
        if (writes && written && !explicit_mut) fail("read-only receiver");
        if (explicit_mut && !writes) fail("unsupported non-void mutable method");
        if (derived && writes) fail("derived write unsupported");
        const auto symbol=declaring+"."+member+"$arity"+std::to_string(params.size());
        auto [slot,inserted]=families[member].emplace(params.size(),Slot{symbol,visible,writes,std::nullopt});
        if (!inserted)
          fail("duplicate-slot");
        function(symbol);
        current_->parameters=formals;
        current_->parameters.insert(current_->parameters.end(),params.begin(),params.end());
        std::map<std::string,std::int64_t> locals;
        auto scalar = [&]() {
          if (derived && token_.text==receiver) fail("private inherited field");
          if (token_.text==receiver) return add(Kind::Parameter,static_cast<std::int64_t>(field_ref(receiver)));
          const auto local=locals.find(std::string(token_.text));
          if (local!=locals.end()) { next(); return add(Kind::Constant,local->second); }
          const auto it=std::find(params.begin(),params.end(),token_.text);
          if (it!=params.end()) { next(); return add(Kind::Parameter,static_cast<std::int64_t>(fields.size())+(it-params.begin())); }
          return add(Kind::Constant,matcher_literal());
        };
        auto shadowed = [&](const std::string& id) {
          return locals.contains(id) || std::find(params.begin(),params.end(),id)!=params.end();
        };
        auto atom = [&]() {
          if (writes || derived) return scalar();
          const bool explicit_self=token_.text==receiver;
          if (!explicit_self && (token_.text.empty() || !name_start(token_.text) || peek_next()!="("))
            return scalar();
          if (explicit_self) { next(); expect("."); }
          const auto id=name();
          if (explicit_self && token_.text!="(") {
            if (!fields.contains(id)) fail("unknown field");
            return add(Kind::Parameter,static_cast<std::int64_t>(fields.at(id)));
          }
          if (!explicit_self && shadowed(id)) fail("unqualified method call is shadowed");
          if (id=="init" || id=="receive" || id=="handle_state" || id=="constructor")
            fail("reserved receiver operation");
          expect("(");
          std::vector<int> args;
          for (std::size_t i=0;i<fields.size();++i)
            args.push_back(add(Kind::Parameter,static_cast<std::int64_t>(i)));
          if (!take(")")) {
            do {
              if (args.size()>=kInternalArgs) fail("wrong-arity");
              args.push_back(scalar());
            } while (take(","));
            expect(")");
          }
          const auto arity=args.size()-fields.size();
          const int call=add(Kind::Call,0,{},std::move(args));
          pending.push_back({module_.functions.size()-1,static_cast<std::size_t>(call),id,arity});
          return call;
        };
        auto sum = [&]() {
          int value=atom();
          for (std::size_t n=1;token_.text=="+" || token_.text=="-";++n) {
            if (n>=32) fail("class expression budget exceeded");
            const auto op=token_.text=="+" ? Kind::Add : Kind::Sub;
            next();
            value=add(op,0,{}, {value,atom()});
          }
          return value;
        };
        if (writes) {
          const bool directional=take("set");
          slot->second.write_index=field_ref(receiver);
          if (directional) expect_update(); else expect("=");
          current_->result=sum(); expect(";"); expect("return"); expect(";");
        } else {
          // Nested blocks introduce literal locals. Keep both branches in
          // checked IR so unreachable calls cannot bypass slot verification.
          auto block = [&](auto&& recurse,unsigned depth) -> int {
            if (depth>16) fail("receiver block depth");
            const auto outer=locals;
            int value=-1;
            std::vector<int> effects;
            while (token_.text!="}" && token_.text!="else" && token_.text!="fi") {
              if (value>=0) fail("unreachable receiver statement");
              if (take("return")) { value=sum(); expect(";"); }
              else if (take("let")) {
                expect("int"); auto id=name(); expect("=");
                if (shadowed(id) || locals.size()>=32) fail("invalid receiver local");
                locals.emplace(id,matcher_literal()); expect(";");
              } else if (take("if")) {
                const bool yes=take("true");
                if (!yes) expect("false");
                expect("do");
                const int left=recurse(recurse,depth+1);
                const int right=take("else")?recurse(recurse,depth+1):-1;
                expect("fi");
                if ((left<0)!=(right<0)) fail("partial receiver return");
                if (left>=0) value=add(Kind::If,0,{}, {add(Kind::Boolean,yes),left,right});
              } else if (depth==0 && take("for")) {
                expect("("); expect("let"); expect("int"); const auto index=name();
                if (shadowed(index)) fail("duplicate loop binding");
                expect("="); expect("0"); expect(";"); expect(index); expect("<");
                const auto count=matcher_literal();
                if (count<1 || count>16) fail("receiver loop budget");
                expect(";");
                if(token_.text==index) needs_arrow(index);
                expect("set"); expect(index); expect_arrow(index);
                expect(index); expect("+");
                expect("1"); expect(")"); expect("{");
                const auto body=token_;
                const auto cursor=at_;
                for (std::int64_t i=0;i<count;++i) {
                  token_=body; at_=cursor; locals[index]=i;
                  const auto call=atom();
                  if (current_->nodes.at(static_cast<std::size_t>(call)).kind!=Kind::Call)
                    fail("receiver loop requires call");
                  effects.push_back(call);
                  expect(";"); expect("}");
                }
                locals.erase(index);
              } else fail("unsupported receiver statement");
            }
            if (!effects.empty() && value<0) fail("missing receiver result");
            for (auto it=effects.rbegin();it!=effects.rend();++it)
              value=add(Kind::BindInt,0,{}, {*it,value});
            locals=outer;
            return value;
          };
          current_->result=block(block,0);
          if (current_->result<0) fail("missing receiver result");
        }
        expect("}");
      }
      // The shared AOT corpus qualifies overloaded names by source arity.
      // Singletons use their canonical Owner.member target.
      for (auto& [member,overloads] : families) {
        if (overloads.size()!=1 || derived) continue;
        auto& slot=overloads.begin()->second;
        const int index=names_.at(slot.symbol);
        names_.erase(slot.symbol);
        slot.symbol=declaring+"."+member;
        names_.emplace(slot.symbol,index);
        module_.functions.at(static_cast<std::size_t>(index)).name=slot.symbol;
      }
      return families;
    };
    // The static receiver admits a slot. Only its implementation can change.
    // No child may extend the layout or access the root's private fields.
    std::map<std::string,Table> tables;
    std::map<std::string,std::string> parents;
    tables.emplace(owner,methods(owner,false));
    check_contracts(owner,tables.at(owner));
    // Resolve only after all declarations and singleton renaming. Do not
    // freeze an inherited virtual call to the base implementation.
    if (!pending.empty() && token_.text=="define") fail("open receiver calls need virtual slots");
    for (const auto& call : pending) {
      const auto& table=tables.at(owner);
      const auto family=table.find(call.name);
      if (family==table.end()) fail("unknown receiver method");
      const auto slot=family->second.find(call.arity);
      if (slot==family->second.end()) fail("wrong implicit call arity");
      if (slot->second.mutating) fail("read-only self cannot invoke a writer");
      module_.functions.at(call.function).nodes.at(call.node).name=slot->second.symbol;
    }
    while (take("define")) {
      expect("class");
      const auto child=name();
      if (tables.contains(child)) fail("duplicate class");
      if (tables.size()>=kMaxFunctions) fail("class count budget exceeded");
      expect("extends");
      const auto parent=name();
      // Only completed classes can be parents, so ancestry is acyclic.
      if (!tables.contains(parent)) fail("unsupported base class");
      parents.emplace(child,parent);
      implements(child);
      expect("as");
      auto effective=tables.at(parent);
      for (const auto& [member,overloads] : methods(child,true)) {
        auto& family=effective[member];
        for (const auto& [arity,replacement] : overloads) {
          const auto inherited=family.find(arity);
          if (inherited!=family.end()) {
            const auto& base=inherited->second;
            if (!base.visible || !replacement.visible) fail("invalid override visibility");
            if (base.write_index) fail("override receiver mismatch");
          }
          family.insert_or_assign(arity,replacement);
        }
      }
      check_contracts(child,effective);
      tables.emplace(child,std::move(effective));
    }
    expect("pub"); expect("fnc"); expect("main"); expect("(");
    std::string selector;
    if (take("int")) selector=name();
    expect(")"); expect(":"); expect("int"); expect("{");
    function("main");
    if (!selector.empty()) current_->parameters.push_back(selector);
    current_->source_public=true;
    struct Receiver {
      bool writable;
      const Table& declared;
      std::vector<const Table*> choices;
      std::vector<std::int64_t> keys;
      std::vector<int> values;
    };
    std::map<std::string,Receiver> locals;
    std::vector<int> states;
    do {
      expect("let");
      if (locals.size()>=4) fail("class receiver budget exceeded");
      const bool writable=take("mut");
      const auto declared=name();
      const auto local=name();
      if (local==selector) fail("receiver shadows selector");
      expect("=");
      auto allocation=[&]() -> const Table& {
        expect("new");
        const auto concrete=name();
        if (!tables.contains(concrete)) fail("incompatible receiver");
        auto ancestor=concrete;
        while (ancestor!=declared && !contracts.at(ancestor).contains(declared)) {
          if (ancestor==owner) fail("incompatible receiver");
          ancestor=parents.at(ancestor);
        }
        expect("("); expect(")");
        return tables.at(concrete);
      };
      std::vector<const Table*> choices;
      std::vector<std::int64_t> keys;
      while (!selector.empty() && take(selector)) {
        if (keys.size()>=kReceiverChoices-1) fail("receiver choice budget exceeded");
        if (!take("eq")) expect("==");
        keys.push_back(matcher_literal());
        expect("?");
        choices.push_back(&allocation());
        expect(":");
      }
      choices.push_back(&allocation());
      expect(";");
      auto [entry,inserted]=locals.emplace(local,
          Receiver{writable,interfaces.contains(declared)?interfaces.at(declared):tables.at(declared),
                   std::move(choices),std::move(keys),{}});
      if (!inserted) fail("duplicate receiver");
      for (const auto value : initial) {
        states.push_back(add(Kind::Constant,value));
        entry->second.values.push_back(states.back());
      }
    } while (token_.text=="let");
    auto invoke = [&](bool statement) {
      const auto found=locals.find(name());
      if (found==locals.end()) fail("unknown receiver");
      auto& receiver=found->second;
      expect(".");
      const auto member=name();
      expect("(");
      std::vector<int> args;
      for (const int id : receiver.values) args.push_back(add(Kind::IntLocal,id));
      if (!take(")")) {
        do {
          if (args.size()>=kInternalArgs) fail("wrong-arity");
          args.push_back(add(Kind::Constant,matcher_literal()));
        } while (take(","));
        expect(")");
      }
      const auto& families=receiver.declared;
      const auto family=families.find(member);
      if (family==families.end()) fail("unknown-method");
      const auto slot=family->second.find(args.size()-fields.size());
      if (slot==family->second.end()) fail("wrong-arity");
      if (!slot->second.visible) fail("private-access");
      std::vector<const Slot*> targets;
      for (const auto* table : receiver.choices) {
        const auto& impl=table->at(member).at(slot->first);
        if (impl.write_index.has_value()!=slot->second.mutating ||
            (!targets.empty() && impl.write_index!=targets.front()->write_index))
          fail("inconsistent receiver mutation");
        targets.push_back(&impl);
      }
      const auto& target=*targets.front();
      if (target.write_index && !receiver.writable) fail("immutable receiver");
      if (target.write_index.has_value()!=statement) fail("unsupported method result context");
      int call;
      if (std::all_of(targets.begin(),targets.end(),
                      [&](const Slot* impl){return impl->symbol==target.symbol;})) {
        call=add(Kind::Call,0,target.symbol,std::move(args));
      } else {
        // Each lazy call owns its literal and field leaves. Fold from the
        // fallback backwards so repeated keys retain first-match semantics.
        call=add(Kind::Call,0,targets.back()->symbol,args);
        for (std::size_t i=receiver.keys.size();i-->0;) {
          std::vector<int> copies;
          for (const int id : args) {
            const auto& leaf=current_->nodes.at(static_cast<std::size_t>(id));
            copies.push_back(add(leaf.kind,leaf.value));
          }
          const int yes=add(Kind::Call,0,targets[i]->symbol,std::move(copies));
          const int input=add(Kind::Parameter,0);
          const int key=add(Kind::Constant,receiver.keys[i]);
          const int condition=add(Kind::Equal,0,{}, {input,key});
          call=add(Kind::If,0,{}, {condition,yes,call});
        }
      }
      if (target.write_index) receiver.values.at(*target.write_index)=call;
      return call;
    };
    for (std::size_t updates=0;!take("return");++updates) {
      if (updates>=32) fail("class update budget exceeded");
      states.push_back(invoke(true));
      expect(";");
    }
    int value=invoke(false);
    for (std::size_t n=1;take("+");++n) {
      if (n>=32) fail("class expression budget exceeded");
      value=add(Kind::Add,0,{}, {value,invoke(false)});
    }
    expect(";"); expect("}");
    if (!token_.text.empty()) fail("trailing class source");
    for (auto it=states.rbegin();it!=states.rend();++it)
      value=add(Kind::BindInt,0,{}, {*it,value});
    current_->result=value;
  }
  void next() {
    while (at_<text_.size()) {
      const char c=text_[at_];
      if (space(c)) {++at_; continue;}
      if (c=='/' && at_+1<text_.size() && text_[at_+1]=='/') {
        at_+=2;
        while (at_<text_.size() && text_[at_]!='\n' && text_[at_]!='\r') ++at_;
        continue;
      }
      if (c=='/' && at_+1<text_.size() && text_[at_+1]=='*') {
        const auto start=at_;
        at_+=2;
        std::size_t depth=1;
        while (depth) {
          if (at_==text_.size())
            throw std::runtime_error("unterminated block comment at byte "+std::to_string(start));
          if (at_+1<text_.size() && text_[at_]=='/' && text_[at_+1]=='*') {
            if (++depth>128)
              throw std::runtime_error("block comment nesting too deep at byte "+std::to_string(start));
            at_+=2;
          } else if (at_+1<text_.size() && text_[at_]=='*' && text_[at_+1]=='/') {
            --depth; at_+=2;
          } else ++at_;
        }
        continue;
      }
      break;
    }
    const std::size_t begin=at_;
    if (at_==text_.size()) {token_={{},begin}; return;}
    if (const auto edit=edits_.find(begin); edit!=edits_.end()) {
      at_=edit->second.end;
      if (edit->second.name.empty()) return next();
      token_={edit->second.name,begin};
      return;
    }
    const char c=text_[at_++];
    if (c=='@')
      throw std::runtime_error("annotations require typed target validation and AOT lowering; unsupported in Forge native-call compiler at byte "+
                               std::to_string(begin));
    // Canonical Unicode suspension markers are effects, never scalar names.
    if (text_.substr(begin,3)=="\xE2\xA7\x96" || text_.substr(begin,3)=="\xE2\x88\x82")
      throw std::runtime_error("E_SUSPENDS_UNLOWERED: suspension requires checked continuation lowering at byte "+std::to_string(begin));
    const auto scalar=unicode_at(text_,begin);
    if (scalar.width && portable_name_start(scalar.value)) {
      at_=begin+scalar.width;
      while (name_part_at(text_,at_)) at_+=unicode_at(text_,at_).width;
      const auto word=text_.substr(begin,at_-begin);
      if(word=="return" && at_<text_.size() && text_[at_]=='?') {
        ++at_;
        if(at_<text_.size() && text_[at_]=='=') ++at_;
        token_={text_.substr(begin,at_-begin),begin};
        return;
      }
      if (execution_domain_word(word))
        throw std::runtime_error("execution region requires verified CPU/GPU Task lowering; unsupported execution domain: typed effect graph required; no implicit CPU fallback at byte "+std::to_string(begin));
      if (word=="with" && source_syntax::with_update_brace_follows(text_,at_))
        throw std::runtime_error("WITH_BACKEND_UNSUPPORTED: immutable with requires typed ownership, owned layout and checked drop lowering at byte "+std::to_string(begin));
      if (word=="critical")
        throw std::runtime_error("E_CRITICAL_UNLOWERED: critical requires scheduler-owned nonsuspending gate lowering at byte "+std::to_string(begin));
      if (word=="suspends" || word=="susp" || word=="suspend")
        throw std::runtime_error("E_SUSPENDS_UNLOWERED: suspension requires checked continuation lowering at byte "+std::to_string(begin));
      if (word=="unsafe")
        throw std::runtime_error("UNSAFE_BACKEND_UNSUPPORTED: unsafe requires checked effects and capability lowering at byte "+std::to_string(begin));
      const bool bang_keyword=word=="trap" || word=="throw" || word=="raise" ||
          word=="panic" || word=="copy" || word=="take" || word=="move" || word=="borrow" ||
          word=="share" || word=="pin" || word=="drop" || word=="pipe" ||
          word=="rpipe" || word=="stop" || word=="expand";
      const bool word_neq=text_.substr(at_,3)=="!eq" &&
          (at_+3==text_.size() || !name_part_at(text_,at_+3));
      if (bang_keyword && at_<text_.size() && text_[at_]=='!' &&
          text_.substr(at_,2)!="!=" && !word_neq) {
        const auto suffix=word=="copy" && text_.substr(at_,2)=="!!" ? 2u : 1u;
        const auto after=at_+suffix;
        if (after>=text_.size() || !space(text_[after]))
          throw std::runtime_error("E_BANG_KEYWORD_WHITESPACE: whitespace required after bang keyword at byte "+
                                   std::to_string(begin));
        // Only trap is admitted by this restricted native-call frontend.
        // Other keywords keep their existing fail-closed lowering gates.
        if (word=="trap") ++at_;
        else if (word=="take" || word=="move" || word=="copy" || word=="share" || word=="borrow")
          throw std::runtime_error("BANG_KEYWORD_NATIVE_CALL_UNSUPPORTED: typed lowering required at byte "+std::to_string(begin));
      }
    } else if (scalar.value==0xacu && scalar.width==2) {
      at_=begin+scalar.width;
    } else if (digit(c)) {
      while (at_<text_.size() && digit(text_[at_])) ++at_;
    } else if (c=='!' && text_.substr(begin,3)=="!eq" &&
               (begin+3==text_.size() || !name_part_at(text_,begin+3))) {
      at_=begin+3;
    } else if ((c=='<'||c=='>'||c=='='||c=='!') &&
               at_<text_.size() && text_[at_]=='=') {
      ++at_;
    } else if ((c=='&'||c=='|') && at_<text_.size() && text_[at_]==c) {
      ++at_;
    } else if (c=='-' && at_<text_.size() && text_[at_]=='>') {
      ++at_;
    } else if (c=='^' && at_<text_.size() && text_[at_]=='?') {
      ++at_;
      if(at_<text_.size() && text_[at_]=='=') ++at_;
    } else if (c=='^' && at_<text_.size() && text_[at_]=='^') {
      ++at_;
    } else if (std::string_view("()+-*/{}[];:,<>=^?&!.").find(c)==std::string_view::npos && !(matcher_profile_ && c=='|')) {
      at_=begin;
      token_={{},begin};
      fail("invalid character");
    }
    token_={atto::forge::resolve_type_word(text_.substr(begin,at_-begin),token_.text=="."),begin};
    if (token_.text=="and" || token_.text=="or" || token_.text=="xor")
      fail("reserved logical word; use typed symbolic operators");
    // The native-call profile has no trusted module graph, typed symbol table,
    // or verified compiler-owned std module bindings. Reject imports at the
    // token boundary, including inside unreachable declarations, instead of
    // misreporting them as malformed scalar function definitions.
    if (token_.text=="import")
      fail("source imports require verified module graph lowering");
    if (token_.text=="operator")
      fail("user-defined operator overloading is forbidden");
  }
  std::string_view peek_next() {
    const auto save_at=at_;
    const auto save_token=token_;
    next();
    const auto result=token_.text;
    at_=save_at;
    token_=save_token;
    return result;
  }
  bool take(std::string_view s) {
    if (token_.text!=s) return false;
    next(); return true;
  }
  void expect(std::string_view s) {if(!take(s))fail("unexpected token");}
  [[noreturn]] void needs_arrow(std::string_view name) {
    fail(("E_ASSIGN_NEEDS_ARROW: write `set "+std::string(name)+" <- value` to give a variable a new value").c_str());
  }
  // After `set name`: a variable takes only the arrow.
  void expect_arrow(std::string_view name) {
    if(token_.text=="=") needs_arrow(name);
    expect_update();
  }
  // After `set place`: the arrow `<-`, or `=` for a field. The arrow is two
  // tokens here, because `a<-b` is also a comparison with a negative number.
  void expect_update() {
    if(take("="))return;
    const auto less=token_.offset;
    expect("<");
    if(token_.offset!=less+1)fail("unexpected token");
    expect("-");
  }
  std::string identifier() {
    if (!name_start(token_.text)) fail("expected identifier");
    if (reserved_predicate_word(token_.text)) fail("reserved predicate word");
    if (atto::forge::sized_primitive_name(token_.text)) fail("reserved primitive type name");
    if(matcher_constants_.contains(std::string(token_.text))) fail("compile-time Pattern cannot escape or be shadowed");
    if (token_.text=="return?" || token_.text=="return?=")
      fail("conditional return marker is statement-only");
    const std::string result(token_.text);
    next();
    return result;
  }
  int add(Kind kind,std::int64_t value=0,std::string name={},std::vector<int> children={}) {
    const auto function_cap=matcher_profile_?kMaxMatcherNodesPerFunction:kMaxNodesPerFunction;
    if (++node_count_>kMaxNodes)
      throw std::runtime_error("callable AST node budget exceeded: unit limit="+
        std::to_string(kMaxNodes)+" function="+current_->name+" at byte "+std::to_string(token_.offset));
    if (current_->nodes.size()>=function_cap)
      throw std::runtime_error("callable AST node budget exceeded: function limit="+
        std::to_string(function_cap)+" function="+current_->name+" at byte "+std::to_string(token_.offset));
    const int idx=static_cast<int>(current_->nodes.size());
    current_->nodes.push_back({kind,value,std::move(name),std::move(children),-1});
    return idx;
  }
  bool is_boolean(int id) const {
    return boolean_kind(current_->nodes.at(static_cast<std::size_t>(id)).kind);
  }
  void require_integer(int id) const {
    if (is_boolean(id)) fail("Boolean is not an int in the Forge callable subset");
  }
  void require_boolean(int id) const {
    if (!is_boolean(id)) fail("condition_not_bool: conditional requires bool");
  }
  void definition() {
    bool defining=false,public_=false;
    while (token_.text=="define" || token_.text=="pub") {
      if (take("define")) {if(defining)fail("duplicate define");defining=true;}
      else if (take("pub")) {if(public_)fail("duplicate pub");public_=true;}
    }
    // A scalar call graph cannot grant a protected region or actor identity.
    if (token_.text=="async") fail("ASYNC_BACKEND_UNSUPPORTED: async/Future requires scheduler-aware continuation lowering");
    if (take("state")) {
      if (token_.text=="container" || token_.text=="on")
        fail("STATE_CONTAINER_BACKEND_UNSUPPORTED: protected heap region and critical guard lowering required");
      fail("unexpected declaration after state");
    }
    if (take("virtual")) {
      if (token_.text=="actor")
        fail("VIRTUAL_ACTOR_BACKEND_UNSUPPORTED: logical key and activation fencing required");
      fail("unexpected declaration after virtual");
    }
    // This independent native-call frontend must reject the same HTTP actor
    // forms as the scalar Forge parser, before any callable IR is produced.
    if (token_.text=="http")
      fail("HTTP_ACTOR_BACKEND_UNSUPPORTED: Forge native-call source has no HTTP actor scheduling or physical shutdown lowering");
    if (take("serial")) {
      if (token_.text=="http")
        fail("HTTP_ACTOR_BACKEND_UNSUPPORTED: Forge native-call source has no HTTP actor scheduling or physical shutdown lowering");
      fail("SERIAL_ACTOR_BACKEND_UNSUPPORTED: Forge native-call compiler has no source serial actor lowering");
    }
    if (out_of_line_ && token_.text=="class") { nominal_class(); return; }
    std::string owner;
    const bool method=take("mtd");
    if (retain_index_names_ && (method || token_.text=="routine"))
      fail("index profile does not retain routine or mtd identity");
    if (method) owner=method_receiver();
    else if (!take("routine")) expect("fnc");
    const std::string declared=identifier();
    const std::string name=method?owner+"."+declared:declared;
    if (name=="init") fail("init lifecycle requires once-only reachable initialization lowering");
    if (name=="int"||name=="bool"||name=="return"||name=="if"||name=="else"||name=="then")
      fail("reserved function name");
    if (names_.contains(name))fail(method?"duplicate method":"duplicate function");
    if (module_.functions.size()>=kMaxFunctions)fail("function count budget exceeded");
    const int index=static_cast<int>(module_.functions.size());
    names_[name]=index;
    module_.functions.push_back({name,{},{}});
    current_=&module_.functions.back();
    current_->source_public=public_;
    local_name_.clear(); local_source_=-1; payload_bindings_.clear(); int_locals_.clear();
    receivers_.clear();
    if (method) receivers_.emplace("self",owner);
    expect("(");
    if (token_.text!=")") {
      do {
        bool typed_bool=take("bool");
        const bool type_first=typed_bool||take("int");
        if (type_first && token_.text=="?")
          fail("E_OPTION_TYPE_ABI_UNSUPPORTED: required Option<int> formal needs tagged argument ABI");
        const std::string param=identifier();
        if (token_.text=="?")
          fail("E_OPTIONAL_FORMAL_ABI_UNSUPPORTED: omittable formal requires checked omission/default ABI");
        if (param=="int"||param=="bool"||param=="if"||param=="then"||param=="else"||
            param=="return"||param=="fnc"||receivers_.contains(param)||
            std::find(current_->parameters.begin(),current_->parameters.end(),param)
            !=current_->parameters.end())fail("invalid or duplicate parameter");
        if(!type_first) { expect(":"); typed_bool=take("bool"); if(!typed_bool) expect("int"); }
        if (token_.text=="?") fail("E_OPTION_TYPE_ABI_UNSUPPORTED: required Option<int> formal needs tagged argument ABI");
        if (token_.text=="=") fail("E_PARAMETER_DEFAULT_REQUIRES_NAME_QUESTION: defaults require omittable name-level '?'");
        current_->parameters.push_back(param);
        current_->boolean_parameters.push_back(typed_bool);
        if(current_->parameters.size()>(name=="main"?kEntryArgs:kInternalArgs))fail("function parameter budget exceeded");
        if (!take(","))break;
      } while(true);
    }
    expect(")");
    if(!take(":"))expect("->");
    if (take("Result")) {
      expect("<");expect("int");expect(",");expect("Error");expect(">");
      current_->returns_scalar_result=true;
      expect("{");
      int binding=-1;
      if (take("val")) {
        const auto name_local=identifier();
        if (std::find(current_->parameters.begin(),current_->parameters.end(),name_local)!=current_->parameters.end())
          fail("Result binding shadows a parameter");
        expect("=");
        binding=factor(0);
        if (current_->nodes.at(static_cast<std::size_t>(binding)).kind!=Kind::Call)
          fail("postfix ? requires a Result callable");
        current_->nodes.at(static_cast<std::size_t>(binding)).kind=Kind::ResultCall;
        expect("?"); expect(";");
        local_name_=name_local; local_source_=binding;
      }
      if (!take("^")) expect("return");
      const int terminal=trapped_return(0);
      expect(";");
      current_->result=binding<0?terminal:add(Kind::BindResult,0,{}, {binding,terminal});
    } else if (take("Option")) {
      expect("<");expect("int");expect(">");
      current_->returns_scalar_option=true;
      expect("{");
      current_->result=option_terminal_body(0);
    } else if (take("void")) {
      if (retain_index_names_) fail("index profile does not retain void callables");
      if (name=="main") fail("void entry is unsupported; main returns int");
      current_->returns_void=true;
      expect("{");
      current_->result=terminal_body(0);
    } else {
      current_->returns_bool=take("bool");
      if(!current_->returns_bool) expect("int");
      expect("{");
      if (name=="main" && !current_->returns_bool &&
          token_.text=="val" && peek_next()=="Option")
        current_->result=closed_trap_status_body(0);
      else current_->result=terminal_body(0);
    }
    expect("}");
  }
  // One immutable, nonescaping Option local. Lower the later trap status
  // directly to the existing verified native OptionMatch. The subject stays
  // outside a Trap node: initializer arithmetic failures must still escape.
  int closed_trap_status_body(std::size_t d) {
    depth(d);
    expect("val"); expect("Option"); expect("<"); expect("int"); expect(">");
    const auto binding=identifier();
    if(binding=="_" || binding=="int" || binding=="bool" ||
       binding=="main" || binding=="const" || binding=="let" ||
       binding=="set" || binding=="fnc" || binding=="return" ||
       binding=="if" || binding=="then" || binding=="else" ||
       binding=="do" || binding=="while" || binding=="loop" ||
       binding=="break" || binding=="continue" ||
       names_.contains(binding) ||
       std::find(current_->parameters.begin(),current_->parameters.end(),binding)!=current_->parameters.end())
      fail("invalid closed Option local name");
    expect("=");
    if(token_.text!="Some" && token_.text!="None" && token_.text!="if")
      fail("closed Option status requires a constructor or lazy conditional");
    const int subject=option_return(d+1);
    expect(";");
    if(!take("^")) expect("return");
    expect("(");
    if(!take("trap!")) expect("trap");
    if(identifier()!=binding) fail("closed Option status requires exact local");
    expect(")"); expect(".");
    const bool wants_ok=take("is_ok");
    if(!wants_ok) expect("is_err");
    expect("("); expect(")"); expect("?");
    const int yes=expr(d+1); require_integer(yes);
    expect(":");
    const int no=expr(d+1); require_integer(no);
    expect(";");
    // Complete body required. The whitelist excludes calls, captures,
    // other sums/matches, ownership operations and references to the local.
    if(token_.text!="}") fail("closed Option status requires terminal return");
    for(const auto& node:current_->nodes)
      if(!closed_trap_status_kind(node.kind))
        fail("unsupported closed Option status operand");
    const auto children=trap_status_match_children(subject,yes,no,wants_ok);
    return add(Kind::OptionMatch,0,{},std::vector<int>(children.begin(),children.end()));
  }
  // Closed Option return guard chain: lower a terminating guard to the
  // existing typed, lazy OptionIf. Immutable int locals only; no tagged locals, loops or fallthrough
  // paths are admitted; every suffix must still terminate with Option<int>.
  int option_terminal_body(std::size_t d) {
    depth(d);
    if (token_.text=="let" || token_.text=="const" || token_.text=="val") {
      next();
      expect("int");
      const auto name=identifier();
      if(name=="_" || name=="Xor" || name=="int" || name=="bool" ||
         name=="const" || name=="let" || name=="val" || name=="mut" ||
         name=="set" || name=="fnc" || name=="pub" || name=="define" ||
         name=="if" || name=="then" || name=="else" || name=="fi" ||
         name=="do" || name=="return" || name=="while" || name=="loop" ||
         name=="break" || name=="continue" || name=="Some" || name=="None" ||
         int_locals_.contains(name) || names_.contains(name) ||
         std::find(current_->parameters.begin(),current_->parameters.end(),name)!=current_->parameters.end())
        fail("invalid or duplicate Option int local");
      expect("=");
      const int init=expr(d+1);
      require_integer(init);
      expect(";");
      int_locals_.emplace(name,IntBinding{init,false});
      const int suffix=option_terminal_body(d+1);
      int_locals_.erase(name);
      return add(Kind::OptionBindInt,0,{}, {init,suffix});
    }
    if (take("if")) {
      const int predicate=logical_or(d+1);
      require_boolean(predicate);
      expect("then");
      // Only closed terminating branches are admitted. The recursive
      // continuation consumes its own return but never the enclosing fi.
      const int yes=option_terminal_body(d+1);
      expect("fi");
      const int no=option_terminal_body(d+1);
      return add(Kind::OptionIf,0,{}, {predicate,yes,no});
    }
    if (!take("^")) expect("return");
    const int value=option_return(d+1);
    expect(";");
    return value;
  }
  int option_return(std::size_t d) {
    depth(d);
    if (take("Some")) {
      expect("("); const int v=expr(d+1); require_integer(v); expect(")");
      return add(Kind::Some,0,{}, {v});
    }
    if (take("None")) return add(Kind::None);
    if (take("if")) {
      const int pred=logical_or(d+1); require_boolean(pred);
      expect("then"); const int yes=option_return(d+1);
      expect("else"); const int no=option_return(d+1);
      expect("fi");
      return add(Kind::OptionIf,0,{}, {pred,yes,no});
    }
    const int v=factor(d+1);
    auto& node=current_->nodes.at(static_cast<std::size_t>(v));
    if(node.kind!=Kind::Call) fail("Option return requires Some, None or Option call");
    node.kind=Kind::OptionCall;
    return v;
  }
  // A match owns its subject and both lazy arms; the payload reference is
  // a non-owning IR index, independently checked for lexical dominance.
  // A closed integer arm uses the same owning BindInt continuation as
  // function-level locals, with a lexical map entry removed at arm exit.
  int closed_int_match_arm(std::size_t d) {
    depth(d);
    if(take("val") || take("const") || token_.text=="int") {
      expect("int");
      const auto name=identifier();
      if(name=="_" || name=="Xor" || name=="int" || name=="bool" ||
         name=="const" || name=="let" || name=="set" || name=="fnc" ||
         name=="pub" || name=="define" || name=="if" || name=="then" ||
         name=="else" || name=="do" || name=="return" || name=="while" ||
         name=="loop" || name=="break" || name=="continue" ||
         int_locals_.contains(name) || name==local_name_ ||
         std::any_of(payload_bindings_.begin(),payload_bindings_.end(),
           [&](const auto& b){return b.first==name;}) ||
         std::find(current_->parameters.begin(),current_->parameters.end(),name)!=current_->parameters.end())
        fail("invalid or duplicate match arm int local");
      expect("=");
      const int init=expr(d+1);
      require_integer(init);
      expect(";");
      int_locals_.emplace(name,IntBinding{init,false});
      const int suffix=closed_int_match_arm(d+1);
      int_locals_.erase(name);
      return add(Kind::BindInt,0,{}, {init,suffix});
    }
    expect("return");
    const int value=expr(d+1);
    require_integer(value);
    expect(";");
    return value;
  }
  // Closed Boolean coverage. A wildcard owns exactly the remaining cases.
  // Existing explicit match<int> Option/Result syntax is unchanged.
  int closed_bool_match(std::size_t d) {
    depth(d);
    const int subject=expr(d+1);
    require_boolean(subject);
    expect("over");
    int yes=-1,no=-1;
    while(yes<0 || no<0) {
      if(token_.text=="end")fail("nonexhaustive Boolean match");
      expect("on");
      const bool wildcard=take("_");
      const bool positive=!wildcard && take("true");
      if(!wildcard && !positive)expect("false");
      if(!wildcard && (positive?yes:no)>=0)fail("duplicate Boolean match arm");
      expect("->");
      const bool block=take("{");
      const int value=block?closed_int_match_arm(d+1):expr(d+1);
      require_integer(value);
      if(block)expect("}");
      if(wildcard) {
        if(yes<0)yes=value;
        if(no<0)no=value;
      } else {
        (positive?yes:no)=value;
      }
      if(!take(",") && !block && token_.text=="on" && (yes<0 || no<0))
        fail("unexpected token");
    }
    if(token_.text=="on")fail("unreachable Boolean match arm");
    expect("end");
    if(yes==no) {
      // A sole wildcard must still evaluate the subject once, including
      // faults. Use the Boolean-local encoding and one owning continuation.
      const int one=add(Kind::Constant,1), zero=add(Kind::Constant,0);
      const int evaluated=add(Kind::Ternary,0,{}, {subject,one,zero});
      return add(Kind::BindInt,0,{}, {evaluated,yes});
    }
    return add(Kind::If,0,{}, {subject,yes,no});
  }
  std::int64_t matcher_literal() {
    const auto [is_bool,value]=conditional_literal();
    if(is_bool)fail("matcher requires signed i64 literal");
    return value;
  }
  std::vector<std::int64_t> read_matcher_descriptor(const std::string& declaring) {
    if(take("on"))return {matcher_literal()};
    expect("match"); expect("|");
    const auto parameter=identifier();
    if(parameter=="_" || parameter=="Pattern" || parameter==declaring ||
       parameter=="fnc" || parameter=="const" || parameter=="return" || parameter=="int" || parameter=="bool")
      fail("reserved or shadowed matcher parameter");
    expect("|");expect("->");
    std::vector<std::int64_t> values;
    do {
      if(values.size()>=64)fail("matcher alternatives exceed 64");
      if(token_.text!=parameter)fail("matcher must compare its own subject");
      next();
      if(!take("eq") && !take("=="))fail("matcher requires exact integer equality");
      const auto value=matcher_literal();
      if(std::find(values.begin(),values.end(),value)!=values.end())fail("duplicate matcher alternative");
      values.push_back(value);
    }while(take("||"));
    return values;
  }
  void read_pattern_constant() {
    expect("const");expect("Pattern");
    const bool array=take("[");if(array)expect("]");
    const auto name=identifier();
    if(name=="_"||name=="Pattern"||name=="main"||name=="int"||name=="bool"||name=="fnc"||name=="const"||name=="return"||
       matcher_constants_.size()>=128)fail("reserved or excessive Pattern name");
    expect("=");
    MatcherDescriptor desc{array,{}};
    if(array)expect("[");
    do {
      if(desc.elements.size()>=64)fail("Pattern array exceeds 64");
      desc.elements.push_back(read_matcher_descriptor(name));
    }while(array&&take(","));
    if(array)expect("]");
    expect(";");
    matcher_constants_.emplace(name,std::move(desc));
  }
  int matcher_membership(int subject,const std::vector<std::int64_t>& values,std::size_t lo,std::size_t hi) {
    if(hi-lo==1) {
      const int read=add(Kind::IntLocal,subject);
      const int literal=add(Kind::Constant,values[lo]);
      return add(Kind::Equal,0,{}, {read,literal});
    }
    const auto mid=lo+(hi-lo)/2;
    const int left=matcher_membership(subject,values,lo,mid);
    const int right=matcher_membership(subject,values,mid,hi);
    return add(Kind::Or,0,{}, {left,right});
  }
  int finite_matcher(std::size_t d) {
    depth(d);
    expect("<");expect("int");expect(">");
    const int subject=expr(d+1);require_integer(subject);
    expect("over");
    std::vector<std::pair<int,int>> arms;
    std::vector<std::int64_t> seen;
    int fallback=-1;
    while(fallback<0) {
      if(take("_")) {
        expect("->");
        fallback=expr(d+1);require_integer(fallback);
        take(";");
        expect("end");
        break;
      }
      if(arms.size()>=64)fail("matcher arm limit");
      std::vector<std::int64_t> values;
      if(take("on"))values={matcher_literal()};
      else {
        const auto found=matcher_constants_.find(std::string(token_.text));
        if(found==matcher_constants_.end())fail("unknown matcher descriptor or missing fallback");
        next();
        std::size_t index=0;
        if(found->second.array) {
          expect("[");
          const auto n=matcher_literal();
          expect("]");
          if(n<0||static_cast<std::uint64_t>(n)>=found->second.elements.size())fail("matcher index out of range");
          index=static_cast<std::size_t>(n);
        }
        values=found->second.elements.at(index);
      }
      for(auto v:values) {
        if(std::find(seen.begin(),seen.end(),v)!=seen.end())fail("overlapping matcher arm");
        seen.push_back(v);
      }
      expect("->");
      const int value=expr(d+1);require_integer(value);
      const int test=matcher_membership(subject,values,0,values.size());
      arms.emplace_back(test,value);
      if(!take(","))expect(";");
    }
    if(arms.empty())fail("matcher requires nonfallback arm");
    for(auto it=arms.rbegin();it!=arms.rend();++it)
      fallback=add(Kind::If,0,{}, {it->first,it->second,fallback});
    return add(Kind::BindInt,0,{}, {subject,fallback});
  }
  int scalar_match(std::size_t d) {
    if(matcher_profile_)return finite_matcher(d+1);
    depth(d);
    if(!take("<"))return closed_bool_match(d+1);
    expect("int");expect(">");
    const bool explicit_result=token_.text=="trap" || token_.text=="trap!" || token_.text=="Ok";
    const int subject=explicit_result?trapped_return(d+1):option_return(d+1);
    expect("over");
    expect("on");
    const bool result=token_.text=="Ok" || token_.text=="Err";
    if(explicit_result && !result) fail("Result match requires Ok and Err arms");
    if(result && !explicit_result) {
      auto& node=current_->nodes.at(static_cast<std::size_t>(subject));
      if(node.kind!=Kind::OptionCall) fail("Result match requires Result subject");
      node.kind=Kind::ResultCall;
    }
    int some=-1,none=-1;
    for(int arm=0;arm<2;++arm) {
      if(arm!=0)expect("on");
      const bool is_some=take(result?"Ok":"Some");
      if(!is_some)expect(result?"Err":"None");
      if((is_some?some:none)>=0)fail(result?"duplicate Result match arm":"duplicate Option match arm");
      bool bound=false;
      if(is_some) {
        expect("(");
        if(token_.text!=")") {
          auto name=identifier();
          if(name=="Xor")fail("unsupported Option payload binding name");
          if(name!="_") {
            payload_bindings_.emplace_back(std::move(name),subject);
            bound=true;
          }
        }
        expect(")");
      } else if(result) {
        expect("(");
        if(token_.text!=")" && !take("_"))fail("Err binding requires nominal Error payload lowering");
        expect(")");
      }
      if(take(":"))expect("int");
      expect("->");
      const int value=expr(d+1);
      require_integer(value);
      if(bound)payload_bindings_.pop_back();
      if(is_some)some=value;else none=value;
      if(arm==0)expect(",");else take(",");
    }
    expect("end");
    if(some<0||none<0)fail("nonexhaustive Option match");
    return add(result?Kind::ResultMatch:Kind::OptionMatch,0,{}, {subject,some,none});
  }
  // Java parses trap as a unary operator. This terminal Result
  // admission accepts repeated trap aliases as one flat capture boundary.
  int trapped_return(std::size_t d) {
    depth(d);
    if (take("Ok")) {
      expect("("); const int v=expr(d+1); require_integer(v); expect(")");
      return add(Kind::Ok,0,{}, {v});
    }
    if (token_.text=="Err") fail("Err requires typed Error payload lowering");
    if (!take("trap") && !take("trap!")) {
      const int value=factor(d+1);
      auto& n=current_->nodes.at(static_cast<std::size_t>(value));
      if(n.kind!=Kind::Call) fail("scalar Result entry requires explicit trap or Result call");
      n.kind=Kind::ResultCall;
      return value;
    }
    while (token_.text=="trap" || token_.text=="trap!") {
      depth(++d); next();
    }
    const int operand=token_.text=="Ok"?trapped_return(d+1):factor(d+1);
    require_integer(operand);
    return add(Kind::Trap,0,{}, {operand});
  }
  // Parse restricted return/if/guard statements into a temporary control tree.
  // An absent branch or suffix means fallthrough, not a default result.
  // Lower only after parsing the whole body so each continuation has the
  // correct lexical destination. The final verified IR remains an owned tree.
  struct Flow {
    int expression;
    int yes=-1, no=-1, after=-1;
    bool returning=false, falls=false;
    bool conditional_return=false, binding=false;
    // `discard` is a statement call; `empty` is the end of a void path.
    bool discard=false, empty=false;
    std::string binding_name{};
    IndexLocalKind binding_kind=IndexLocalKind::Immutable;
    std::vector<std::pair<bool,std::int64_t>> selectors{};
  };
  bool flow_boundary() const {
    return token_.text.empty() || token_.text=="}" || token_.text=="fi" ||
           token_.text=="elif" || token_.text=="else" || token_.text=="end";
  }
  // Closed literal profile: no operand duplication, no implicit truthiness
  // outside these four statement markers, and no new guest storage.
  std::pair<bool,std::int64_t> conditional_literal() {
    if(take("true")) return {true,1};
    if(take("false")) return {true,0};
    const bool negative=take("-");
    const auto bytes=token_.text;
    if(bytes.empty() || !digit(bytes.front()))
      fail("conditional return closed scalar literal required");
    if(negative && bytes=="9223372036854775808") {
      next(); return {false,std::numeric_limits<std::int64_t>::min()};
    }
    std::int64_t value=0;
    const auto parsed=std::from_chars(bytes.data(),bytes.data()+bytes.size(),value);
    if(parsed.ec!=std::errc{} || parsed.ptr!=bytes.data()+bytes.size())
      fail("conditional return invalid signed i64 literal");
    next();
    return {false,negative?-value:value};
  }
  bool conditional_marker() const {
    return token_.text=="^?" || token_.text=="return?" ||
           token_.text=="^?=" || token_.text=="return?=";
  }
  int parse_flow(std::vector<Flow>& flows,std::size_t d,bool allow_bindings=false,
                 std::string_view chain={}) {
    depth(d);
    Flow flow{-1};
    if(current_->returns_void && chain.empty() && flow_boundary()) {
      flow.empty=flow.falls=true;
      return push_flow(flows,std::move(flow));
    }
    const bool prefixed=take("do");
    if(!prefixed && (token_.text=="const" || token_.text=="val" || token_.text=="let")) {
      const bool writable=token_.text=="let";
      next();
      if(receiver_follows()) {
        if(!allow_bindings) fail("receiver local requires function-level scope");
        const auto receiver=receiver_local();
        if(flow_boundary() && !current_->returns_void) fail("receiver local requires terminal continuation");
        const int id=parse_flow(flows,d+1,allow_bindings);
        receivers_.erase(receiver);
        return id;
      }
      if(!allow_bindings || current_->returns_bool)
        fail("ordinary int local requires function-level int callable");
      const bool boolean=take("bool");
      if(boolean && (writable || retain_index_names_))
        fail("typed Boolean local requires immutable executable callable; index and mutable Boolean locals not lowered");
      if(!boolean) { if(writable) expect("int"); else take("int"); }
      const auto name=identifier();
      if(name=="_" || name=="Xor" || name=="int" || name=="bool" ||
         name=="const" || name=="let" || name=="set" || name=="fnc" ||
         name=="pub" || name=="define" || name=="if" || name=="then" ||
         name=="else" || name=="do" || name=="return" || name=="while" ||
         name=="loop" || name=="break" || name=="continue" ||
         int_locals_.contains(name) || receivers_.contains(name) ||
         std::find(current_->parameters.begin(),current_->parameters.end(),name)!=current_->parameters.end())
        fail("invalid or duplicate immutable int local");
      expect("=");
      flow.expression=expr(d+1);
      if(boolean) {
        require_boolean(flow.expression);
        const int one=add(Kind::Constant,1), zero=add(Kind::Constant,0);
        flow.expression=add(Kind::Ternary,0,{}, {flow.expression,one,zero});
      } else require_integer(flow.expression);
      expect(";");
      flow.binding=true;
      if(retain_index_names_){flow.binding_name=name;flow.binding_kind=writable?IndexLocalKind::Mutable:IndexLocalKind::Immutable;}
      if(flow_boundary() && !current_->returns_void) fail("immutable local requires terminal continuation");
      int_locals_.emplace(name,IntBinding{flow.expression,writable,boolean});
      flow.after=parse_flow(flows,d+1,allow_bindings);
      int_locals_.erase(name);
      flow.falls=flows.at(static_cast<std::size_t>(flow.after)).falls;
    } else if(!prefixed && take("set")) {
      writes_.insert(current_->name);
      if(!allow_bindings || current_->returns_bool)
        fail("scalar update requires function-level int callable");
      const auto name=identifier();
      const auto binding=int_locals_.find(name);
      if(binding==int_locals_.end() || !binding->second.writable)
        fail("scalar update requires a mutable int local");
      expect_arrow(name);
      flow.expression=expr(d+1);
      require_integer(flow.expression);
      expect(";");
      if(flow_boundary() && !current_->returns_void) fail("scalar update requires terminal continuation");
      flow.binding=true;
      if(retain_index_names_){flow.binding_name=name;flow.binding_kind=IndexLocalKind::Set;}
      const int previous=binding->second.source;
      binding->second.source=flow.expression;
      flow.after=parse_flow(flows,d+1,allow_bindings);
      binding->second.source=previous;
      flow.falls=flows.at(static_cast<std::size_t>(flow.after)).falls;
    } else if(!prefixed && int_locals_.contains(token_.text) && peek_next()=="=") {
      needs_arrow(token_.text);
    } else if(!prefixed && conditional_marker()) {
      if(current_->returns_void) fail("void callable cannot return a value");
      const bool explicit_selector=token_.text.back()=='=';
      next();
      std::vector<std::pair<bool,std::int64_t>> selectors;
      if(explicit_selector) {
        const bool list=take("[");
        do {
          auto selector=conditional_literal();
          if(selectors.size()>=64) fail("conditional return selector limit");
          if(!selectors.empty() && selectors.front().first!=selector.first)
            fail("conditional return mixed selector types require union lowering");
          if(std::find(selectors.begin(),selectors.end(),selector)!=selectors.end())
            fail("duplicate conditional return selector");
          selectors.push_back(selector);
        } while(list && take(","));
        if(list) expect("]");
      }
      if(!explicit_selector && (token_.text=="Some" || token_.text=="None"))
        flow.expression=option_return(d+1);
      else if(!explicit_selector && (token_.text=="Ok" || token_.text=="trap" || token_.text=="trap!"))
        flow.expression=trapped_return(d+1);
      else {
        flow.expression=expr(d+1);
        // Known typed call identity is authoritative; don't guess a tag
        // from the scalar payload or admit forward-reference type erasure.
        auto& operand=current_->nodes.at(static_cast<std::size_t>(flow.expression));
        if(operand.kind==Kind::Call) {
          const auto target=names_.find(operand.name);
          if(target!=names_.end()) {
            const auto& callee=module_.functions.at(static_cast<std::size_t>(target->second));
            if(callee.returns_scalar_option) operand.kind=Kind::OptionCall;
            else if(callee.returns_scalar_result) operand.kind=Kind::ResultCall;
          }
        }
      }
      expect(";");
      const auto operand_kind=current_->nodes.at(static_cast<std::size_t>(flow.expression)).kind;
      const bool tagged=operand_kind==Kind::Some || operand_kind==Kind::None ||
          operand_kind==Kind::OptionCall || operand_kind==Kind::OptionIf ||
          operand_kind==Kind::Ok || operand_kind==Kind::Trap || operand_kind==Kind::ResultCall;
      if(tagged && (explicit_selector || current_->returns_bool))
        fail("tagged conditional return requires implicit approval and int payload result");
      if(is_boolean(flow.expression)!=current_->returns_bool)
        fail("conditional return operand type does not match callable return type");
      if(explicit_selector && selectors.front().first!=current_->returns_bool)
        fail("conditional return selector type mismatch");
      flow.conditional_return=true;
      flow.selectors=std::move(selectors);
      flow.falls=true;
      if(!flow_boundary()) {
        flow.after=parse_flow(flows,d+1,allow_bindings);
        flow.falls=flows.at(static_cast<std::size_t>(flow.after)).falls;
      }
    } else if(prefixed || token_.text=="if" || !chain.empty()) {
      expect(chain.empty()?"if":"elif");
      flow.expression=logical_or(d+1);
      require_boolean(flow.expression);
      bool braced=false;
      bool imperative=chain=="do";
      if(!chain.empty()) expect(chain);
      else if(prefixed) expect("then");
      else if(take("{")) braced=true;
      // The core policy uses an explicit condition terminator before do.
      // A semicolon is only admitted with do, not as an empty statement.
      else if(take(";")) { expect("do"); imperative=true; }
      else if(take("do")) imperative=true;
      else expect("then");
      const bool explicit_set=take("set");
      const auto legacy_target=int_locals_.find(token_.text);
      if(explicit_set || (legacy_target!=int_locals_.end() && legacy_target->second.writable)) {
        writes_.insert(current_->name);
        if(!allow_bindings || current_->returns_bool || (retain_index_names_ && !index_cfg_versions_))
          fail("guarded update requires qualified function-level int callable");
        const auto name=identifier();
        const auto binding=int_locals_.find(name);
        if(binding==int_locals_.end() || !binding->second.writable)
          fail("guarded update requires a mutable int local");
        if(!explicit_set) needs_arrow(name);
        expect_arrow(name);
        const int updated=expr(d+1);
        require_integer(updated);
        expect(";");
        expect(braced?"}":"fi");
        if(flow_boundary() && !current_->returns_void) fail("guarded update requires terminal continuation");
        const int previous=binding->second.source;
        const int unchanged=add(Kind::IntLocal,previous);
        // One new version; the guard determines whether the RHS executes.
        flow.expression=add(Kind::If,0,{}, {flow.expression,updated,unchanged});
        flow.binding=true;
        binding->second.source=flow.expression;
        flow.after=parse_flow(flows,d+1,allow_bindings);
        binding->second.source=previous;
        flow.falls=flows.at(static_cast<std::size_t>(flow.after)).falls;
      } else {
        if(!imperative || !flow_boundary()) flow.yes=parse_flow(flows,d+1);
        if(braced) expect("}");
        if(!braced && token_.text=="elif") {
          flow.no=parse_flow(flows,d+1,false,imperative?"do":"then");
        } else {
          const auto end_else=token_.offset+token_.text.size();
          if(take("else")) {
            if(braced) expect("{");
            else if(imperative && token_.text=="do" &&
                    text_.substr(end_else,token_.offset-end_else).find_first_of("\r\n")==std::string_view::npos) {
              const auto marker=token_;
              const auto saved=at_;
              next();
              if(token_.text=="if" && text_.substr(marker.offset,token_.offset-marker.offset).find_first_of("\r\n")==std::string_view::npos) {
                token_=marker; at_=saved;
              }
            }
            if(!imperative || !flow_boundary()) flow.no=parse_flow(flows,d+1);
            if(braced) expect("}");
          }
          if(!braced) expect("fi");
        }
        flow.falls=flow.yes<0 || flows.at(static_cast<std::size_t>(flow.yes)).falls ||
                   flow.no<0 || flows.at(static_cast<std::size_t>(flow.no)).falls;
        if(chain.empty() && flow.falls && !flow_boundary()) {
          flow.after=parse_flow(flows,d+1,allow_bindings);
          flow.falls=flows.at(static_cast<std::size_t>(flow.after)).falls;
        }
      }
    } else if(take("guard")) {
      flow.expression=logical_or(d+1);
      require_boolean(flow.expression);
      while(take(",")) {
        const int next_check=logical_or(d+1);
        require_boolean(next_check);
        flow.expression=add(Kind::And,0,{}, {flow.expression,next_check});
      }
      const bool braced=take("{");
      if(!braced) expect("else");
      if(token_.text!="return" && token_.text!="^" && token_.text!="guard")
        fail("guard_failure_requires_return: scalar guard failure must return from callable");
      flow.no=parse_flow(flows,d+1);
      if(flows.at(static_cast<std::size_t>(flow.no)).falls)
        fail("guard_failure_requires_return: scalar guard failure must return from callable");
      expect(braced?"}":"end");
      flow.yes=parse_flow(flows,d+1,allow_bindings);
      flow.falls=flows.at(static_cast<std::size_t>(flow.yes)).falls;
    } else if(statement_call()) {
      // Evaluate the call, keep its faults, and drop the value if it has one.
      if(current_->returns_bool) fail("statement call requires an int or void callable");
      if(retain_index_names_) fail("index profile does not retain statement calls");
      flow.expression=factor(d+1);
      const auto& call=current_->nodes.at(static_cast<std::size_t>(flow.expression));
      if(call.kind!=Kind::Call && call.kind!=Kind::BoolCall) fail("statement must be a call");
      if(const auto target=names_.find(call.name);target!=names_.end()) {
        const auto& callee=module_.functions.at(static_cast<std::size_t>(target->second));
        if(callee.returns_scalar_result || callee.returns_scalar_option)
          fail("statement call cannot drop a Result or Option");
      }
      expect(";");
      flow.binding=flow.discard=flow.falls=true;
      if(!flow_boundary()) {
        flow.after=parse_flow(flows,d+1,allow_bindings);
        flow.falls=flows.at(static_cast<std::size_t>(flow.after)).falls;
      }
    } else {
      flow.expression=terminal_return(d+1);
      flow.returning=true;
    }
    return push_flow(flows,std::move(flow));
  }
  int push_flow(std::vector<Flow>& flows,Flow flow) const {
    if(flows.size()>=kMaxNodesPerFunction) fail("callable control flow budget exceeded");
    const int id=static_cast<int>(flows.size());
    flows.push_back(std::move(flow));
    return id;
  }
  // `name(...)`, `receiver.name(...)`. Words that begin another statement keep
  // their existing refusal.
  bool statement_call() {
    if(!name_start(token_.text) || reserved_predicate_word(token_.text)) return false;
    for(const auto* word:{"return","while","loop","for","do","break","continue","switch","match",
                          "elif","else","then","int","bool","void","spawn","mtd","fnc","routine"})
      if(token_.text==word) return false;
    const auto after=peek_next();
    return after=="(" || (after=="." && receivers_.contains(token_.text));
  }
  // Each cloned expression retains its own operand ownership and internal
  // payload references. No node is shared between mutually exclusive paths.
  int clone_flow_expr(const std::vector<Node>& source,int id,
                      std::map<int,int>& mapped,std::size_t d) {
    depth(d);
    Node node=source.at(static_cast<std::size_t>(id));
    // Elide only a neutral literal whose evaluation cannot fail or have
    // effects. The complete retained subtree still goes through lowering,
    // call binding and the independent verifier. Parser admission is already
    // charged for the original expression; the lowered tree still has its
    // original cap. Never intern or share owning children.
    const auto plain_int=[&](const Node& operand) {
      switch(operand.kind) {
        case Kind::Constant: case Kind::Parameter: case Kind::IntLocal:
        case Kind::Add: case Kind::AddChain: case Kind::Sub: case Kind::Mul: case Kind::Div:
        case Kind::IntegerXor: case Kind::IntegerAnd:
        case Kind::ShiftLeft: case Kind::ShiftLogicalRight: case Kind::ShiftArithmeticRight:
        case Kind::Remainder: case Kind::Modulus: return true;
        case Kind::Call: {
          const auto target=names_.find(operand.name);
          if(target==names_.end()) return false;
          const auto& callee=module_.functions.at(static_cast<std::size_t>(target->second));
          return !callee.returns_bool && !callee.returns_scalar_result && !callee.returns_scalar_option;
        }
        default: return false;
      }
    };
    // Match legacy left-spine identity removal before cloning a compact
    // chain. Only discard literal neutral operands; never reassociate
    // retained expressions or remove an absorbing Boolean operand.
    const bool was_chain=node.kind==Kind::AddChain || node.kind==Kind::AndChain;
    if (!matcher_profile_ && was_chain) {
      const auto operand=[&](int child)->const Node& {return source.at(static_cast<std::size_t>(child));};
      const auto zero=[&](int child) {const auto& n=operand(child);return n.kind==Kind::Constant && n.value==0;};
      std::vector<int> kept;
      if(node.kind==Kind::AddChain) {
        std::size_t first=0;
        if(zero(node.children[0]) && plain_int(operand(node.children[1]))) first=1;
        kept.push_back(node.children[first]);
        for(std::size_t j=first+1;j<node.children.size();++j) {
          // At j>=2 the original left operand was a raw Add spine.
          if(zero(node.children[j]) && (j>=2 || plain_int(operand(kept.front())))) continue;
          kept.push_back(node.children[j]);
        }
      } else {
        const auto& first=operand(node.children[0]);
        const bool drop=first.kind==Kind::Boolean && first.value==1 && boolean_kind(operand(node.children[1]).kind);
        kept.assign(node.children.begin()+(drop?1:0),node.children.end());
      }
      if(kept.size()==1) {
        const int out=clone_flow_expr(source,kept.front(),mapped,d+1);
        mapped.emplace(id,out);
        return out;
      }
      if(kept.size()==2) node.kind=node.kind==Kind::AddChain?Kind::Add:Kind::And;
      node.children=std::move(kept);
    }
    if (!matcher_profile_ && !was_chain && node.children.size()==2) {
      const auto& left=source.at(static_cast<std::size_t>(node.children[0]));
      const auto& right=source.at(static_cast<std::size_t>(node.children[1]));
      int retained=-1;
      if(node.kind==Kind::Add) {
        if(left.kind==Kind::Constant && left.value==0 && plain_int(right))
          retained=node.children[1];
        else if(right.kind==Kind::Constant && right.value==0 && plain_int(left))
          retained=node.children[0];
      } else if(left.kind==Kind::Boolean && boolean_kind(right.kind) &&
                ((node.kind==Kind::And && left.value==1) ||
                 (node.kind==Kind::Or && left.value==0))) {
        retained=node.children[1];
      }
      if(retained>=0) {
        const int out=clone_flow_expr(source,retained,mapped,d+1);
        // Locals use the original initializer's identity, not its opcode.
        // Rebind that identity to the retained root without sharing a child.
        mapped.emplace(id,out);
        return out;
      }
    }
    for(auto& child:node.children) child=clone_flow_expr(source,child,mapped,d+1);
    if(node.kind==Kind::OptionPayload || node.kind==Kind::ResultPayload || node.kind==Kind::Local || node.kind==Kind::IntLocal) {
      const auto found=mapped.find(static_cast<int>(node.value));
      if(found==mapped.end()) fail("callable continuation has an unbound payload");
      node.value=found->second;
    }
    const int out=add(node.kind,node.value,std::move(node.name),std::move(node.children));
    auto& placed=current_->nodes.at(static_cast<std::size_t>(out));
    placed.actual_labels=std::move(node.actual_labels);
    placed.trailing_immediates=std::move(node.trailing_immediates);
    mapped.emplace(id,out);
    return out;
  }
  int lower_flow(const std::vector<Flow>& flows,const std::vector<Node>& source,
                 int id,std::vector<int> continuation,std::size_t d,std::map<int,int> mapped={}) {
    depth(d);
    if(id<0) {
      // A void path may simply end. Its representation is the int 0, which
      // the verifier keeps every caller from reading.
      if(continuation.empty() && current_->returns_void) return add(Kind::Constant,0);
      if(continuation.empty()) fail("unexpected token: callable path requires terminal return");
      id=continuation.back();
      continuation.pop_back();
    }
    const Flow& flow=flows.at(static_cast<std::size_t>(id));
    if(flow.empty) return lower_flow(flows,source,-1,std::move(continuation),d+1,std::move(mapped));
    const int expression=clone_flow_expr(source,flow.expression,mapped,0);
    if(flow.returning) return expression;
    if(flow.binding) {
      if(compact_chains_ && !flow.discard) {
        std::vector<int> children{expression};
        int after=flow.after;
        std::size_t next_depth=d+1;
        // Consecutive immutable bindings only. No movement across branches.
        while(after>=0 && children.size()<kMaxChainOperands &&
              flows.at(static_cast<std::size_t>(after)).binding &&
              !flows.at(static_cast<std::size_t>(after)).discard) {
          depth(next_depth++);
          const auto& binding=flows.at(static_cast<std::size_t>(after));
          children.push_back(clone_flow_expr(source,binding.expression,mapped,0));
          after=binding.after;
        }
        children.push_back(lower_flow(flows,source,after,continuation,next_depth,mapped));
        const auto kind=children.size()==2?Kind::BindInt:Kind::BindSeq;
        return add(kind,0,{},std::move(children));
      }
      const int suffix=lower_flow(flows,source,flow.after,continuation,d+1,mapped);
      const int bind=add(Kind::BindInt,flow.discard?1:0,{}, {expression,suffix});
      if(retain_index_names_&&!flow.binding_name.empty()){
        current_->index_local_names.emplace(bind,flow.binding_name);
        current_->index_local_kinds.emplace(bind,flow.binding_kind);
      }
      return bind;
    }
    if(flow.after>=0) continuation.push_back(flow.after);
    if(flow.conditional_return) {
      const int fallback=lower_flow(flows,source,-1,continuation,d+1,mapped);
      const auto kind=current_->nodes.at(static_cast<std::size_t>(expression)).kind;
      const bool option=kind==Kind::Some || kind==Kind::None ||
                        kind==Kind::OptionCall || kind==Kind::OptionIf;
      const bool result=kind==Kind::Ok || kind==Kind::Trap || kind==Kind::ResultCall;
      if(option || result) {
        if(!flow.selectors.empty() || current_->returns_bool)
          fail("invalid tagged conditional return lowering");
        // Existing verified match evaluates the tagged subject once and
        // only reads the payload on its dominated success branch.
        const int payload=add(option?Kind::OptionPayload:Kind::ResultPayload,expression);
        return add(option?Kind::OptionMatch:Kind::ResultMatch,0,{}, {expression,payload,fallback});
      }
      std::vector<int> children{expression,fallback};
      for(const auto& selector:flow.selectors)
        children.push_back(add(selector.first?Kind::Boolean:Kind::Constant,selector.second));
      return add(current_->returns_bool?Kind::BoolConditionalReturn:Kind::ConditionalReturn,
                 0,{},std::move(children));
    }
    const int yes=lower_flow(flows,source,flow.yes,continuation,d+1,mapped);
    const int no=lower_flow(flows,source,flow.no,continuation,d+1,mapped);
    return add(current_->returns_bool?Kind::BoolIf:Kind::If,0,{}, {expression,yes,no});
  }
  int terminal_body(std::size_t d) {
    std::vector<Flow> flows;
    const int root=parse_flow(flows,d,true);
    if(flows.at(static_cast<std::size_t>(root)).falls && !current_->returns_void)
      fail("unexpected token: callable path requires terminal return");
    // The same budgets are applied again to the expanded tree: a source
    // with many nested fallthrough paths cannot amplify into unbounded IR.
    auto source=std::move(current_->nodes);
    current_->nodes.clear();
    node_count_-=source.size();
    return lower_flow(flows,source,root,{},d);
  }
  int terminal_return(std::size_t d) {
    depth(d);
    if (!take("^")) expect("return");
    if(current_->returns_void) {
      if(!take(";")) fail("void callable cannot return a value");
      return add(Kind::Constant,0);
    }
    const int value=expr(d+1);
    if(current_->returns_bool) require_boolean(value);
    else require_integer(value);
    if (token_.text=="^") fail("single caret is only a return statement; integer XOR uses ^^");
    expect(";");
    return value;
  }
  void depth(std::size_t n) {if(n>kMaxDepth)fail("callable expression nesting too deep");}
  int value_arm(std::size_t d) {
    std::vector<int> prefixes;
    std::vector<std::string> names;
    while(prefixes.size()<=32) {
      if(take("const")) {
        expect("int");
        const auto key=identifier();
        if(int_locals_.contains(key) || key=="_" || key=="else" || key=="elif" ||
           key=="fi" || key=="if" || key=="return" || key=="then" ||
           std::find(current_->parameters.begin(),current_->parameters.end(),key)!=current_->parameters.end())
          fail("invalid or duplicate conditional local");
        expect("=");
        const int init=expr(d+1);
        require_integer(init);
        expect(";");
        int_locals_.emplace(key,IntBinding{init,false});
        names.push_back(key);
        prefixes.push_back(init);
        continue;
      }
      int result=expr(d+1);
      require_integer(result);
      const bool comma=take(",");
      const bool semi=!comma && take(";");
      if(!comma && (token_.text=="else" || token_.text=="elif" || token_.text=="fi" || !semi)) {
        for(const auto& key:names) int_locals_.erase(key);
        for(auto it=prefixes.rbegin();it!=prefixes.rend();++it)
          result=add(Kind::BindInt,0,{}, {*it,result});
        return result;
      }
      prefixes.push_back(result);
    }
    fail("conditional prefix budget exceeded");
  }
  int expr(std::size_t d) {
    depth(d);
    const auto start=current_->nodes.size();
    if (token_.text=="if" || token_.text=="ifnot" || token_.text=="unless") {
      const bool negated=token_.text!="if";
      next();
      int condition=logical_or(d+1);
      require_boolean(condition);
      if (negated) condition=add(Kind::Not,0,{}, {condition});
      expect("then");
      std::vector<std::pair<int,int>> arms;
      arms.emplace_back(condition,value_arm(d));
      while(take("elif")) {
        if(arms.size()>=127) fail("conditional arm budget exceeded");
        condition=logical_or(d+1);
        require_boolean(condition);
        expect("then");
        arms.emplace_back(condition,value_arm(d));
      }
      expect("else");
      int tail=value_arm(d);
      // Without braces, `fi` ends every value `if`, also one with two arms.
      expect("fi");
      check_value_calls(start);
      for(auto it=arms.rbegin();it!=arms.rend();++it)
        tail=add(Kind::If,0,{}, {it->first,it->second,tail});
      return tail;
    }
    const int condition=logical_or(d+1);
    if (take("?")) {
      require_boolean(condition);
      const int yes=ternary_arm(d+1);
      expect(":");
      const int no=ternary_arm(d+1);
      require_integer(yes);
      require_integer(no);
      check_value_calls(start);
      return add(Kind::Ternary,0,{}, {condition,yes,no});
    }
    return condition;
  }
  // Direct braces commit to a single explicit result, not an aggregate
  // or callable return. Keep the verified lazy Ternary tree and native ABI.
  int ternary_arm(std::size_t d) {
    depth(d);
    if (!take("{")) return expr(d+1);
    if (!take("return") && !take("^"))
      fail("E_VALUE_ARM: ternary block requires explicit return or ^; lexical prefixes are not lowered");
    const int value=expr(d+1);
    take(";");
    if (!take("}"))
      fail("E_VALUE_ARM: single-result ternary block requires closing '}'");
    return value;
  }
  int logical_or(std::size_t d) {
    depth(d);
    int left=logical_and(d+1);
    while (take("||")) {
      require_boolean(left);
      const int right=logical_and(d+1);
      require_boolean(right);
      left=add(Kind::Or,0,{}, {left,right});
    }
    return left;
  }
  int logical_and(std::size_t d) {
    depth(d);
    int left=integer_xor(d+1);
    if(compact_chains_ && token_.text=="&&") {
      std::vector<int> operands{left};
      require_boolean(left);
      while(take("&&")) {
        if(operands.size()>=kMaxChainOperands) fail("compact scalar chain operand budget exceeded");
        const int right=integer_xor(d+1);
        require_boolean(right);
        operands.push_back(right);
      }
      const auto kind=operands.size()==2?Kind::And:Kind::AndChain;
      return add(kind,0,{},std::move(operands));
    }
    while (take("&&")) {
      require_boolean(left);
      const int right=integer_xor(d+1);
      require_boolean(right);
      left=add(Kind::And,0,{}, {left,right});
    }
    return left;
  }
  int integer_xor(std::size_t d) {
    depth(d);
    int left=integer_and(d+1);
    while (take("^^")) {
      const int right=integer_and(d+1);
      require_integer(left); require_integer(right);
      left=add(Kind::IntegerXor,0,{}, {left,right});
    }
    return left;
  }
  int integer_and(std::size_t d) {
    depth(d);
    int left=comparison(d+1);
    while(take("&")) {
      const int right=comparison(d+1);
      require_integer(left); require_integer(right);
      left=add(Kind::IntegerAnd,0,{}, {left,right});
    }
    return left;
  }
  int comparison(std::size_t d) {
    depth(d);
    int left=shift(d+1);
    // Bare bang is a prefix operator, never an infix comparison. Keep the
    // established malformed-!eq diagnostic without rejecting !identifier
    // at the start of a valid operand.
    if (token_.text=="¬") fail("unexpected token: invalid character in infix position");
    if (token_.text=="!") fail("invalid character");
    if (token_.text=="<"||token_.text=="<="||token_.text==">"||
        token_.text==">="||token_.text=="=="||token_.text=="!="||
        token_.text=="eq"||token_.text=="neq"||token_.text=="!eq") {
      const std::string op(token_.text);
      next();
      const int right=shift(d+1);
      const bool equality=op=="eq"||op=="neq"||op=="!eq"||op=="=="||op=="!=";
      if (equality) {
        if (is_boolean(left)!=is_boolean(right)) fail("comparison operand type mismatch");
      } else {
        require_integer(left);
        require_integer(right);
      }
      Kind k=Kind::Equal;
      if(op=="<") k=Kind::Less;
      else if(op=="<=") k=Kind::LessEqual;
      else if(op==">") k=Kind::Greater;
      else if(op==">=") k=Kind::GreaterEqual;
      else if(op=="!="||op=="neq"||op=="!eq") k=Kind::NotEqual;
      left=add(k,0,{}, {left,right});
    }
    return left;
  }
  // Only contiguous triple angle tokens or contextual ashr are shifts.
  int shift(std::size_t d) {
    depth(d);
    int left=sum(d+1);
    for (;;) {
      Kind kind;
      if (take("ashr")) kind=Kind::ShiftArithmeticRight;
      else if (token_.text=="<" || token_.text==">") {
        const auto op=token_.text;
        const auto raw=text_.substr(token_.offset,3);
        if (raw!="<<<" && raw!=">>>") {
          const auto pair=text_.substr(token_.offset,2);
          if (pair=="<<" || pair==">>")
            fail("channel/stream I/O is not a bit shift in the native-call profile");
          break;
        }
        kind=op=="<"?Kind::ShiftLeft:Kind::ShiftLogicalRight;
        expect(op); expect(op); expect(op);
      } else break;
      const int right=sum(d+1);
      require_integer(left); require_integer(right);
      left=add(kind,0,{}, {left,right});
    }
    return left;
  }
  int sum(std::size_t d) {
    depth(d);
    int left=term(d+1);
    while (token_.text=="+"||token_.text=="-") {
      if(compact_chains_ && token_.text=="+") {
        std::vector<int> operands{left};
        require_integer(left);
        while(take("+")) {
          if(operands.size()>=kMaxChainOperands) fail("compact scalar chain operand budget exceeded");
          const int right=term(d+1);
          require_integer(right);
          operands.push_back(right);
        }
        const auto kind=operands.size()==2?Kind::Add:Kind::AddChain;
        left=add(kind,0,{},std::move(operands));
      } else {
        const bool plus=take("+");
        if (!plus)expect("-");
        const int right=term(d+1);
        require_integer(left); require_integer(right);
        left=add(plus?Kind::Add:Kind::Sub,0,{}, {left,right});
      }
    }
    return left;
  }
  int term(std::size_t d) {
    depth(d);
    int left=factor(d+1);
    while (token_.text=="*" || token_.text=="/") {
      if(token_.text=="/") fail(atto::forge::int_division_error);
      next();
      const int right=factor(d+1);
      require_integer(left); require_integer(right);
      left=add(Kind::Mul,0,{}, {left,right});
    }
    return left;
  }
  int factor(std::size_t d) {
    depth(d);
    if(token_.text=="spawn")
      fail("E_SPAWN_OPTIONS_UNSUPPORTED: actor spawn requires typed initialization, resource admission and runtime lowering");
    if(take("!") || take("¬")) { const int value=factor(d+1); require_boolean(value); return add(Kind::Not,0,{}, {value}); }
    if(take("+")) { const int value=factor(d+1); require_integer(value); return value; }
    if(take("-")) {
      if(token_.text=="9223372036854775808"){
        next();return add(Kind::Constant,std::numeric_limits<std::int64_t>::min());
      }
      const int zero=add(Kind::Constant,0);
      const int other=factor(d+1);
      require_integer(other);
      return add(Kind::Sub,0,{}, {zero,other});
    }
    if(take("(")) {
      const int x=expr(d+1);
      expect(")");
      return x;
    }
    if (token_.text=="if" || token_.text=="ifnot" || token_.text=="unless") return expr(d+1);
    if(take("match"))return scalar_match(d+1);
    if (take("true")) return add(Kind::Boolean,1);
    if (take("false")) return add(Kind::Boolean,0);
    if (!token_.text.empty() && digit(token_.text.front())) {
      std::int64_t value=0;
      auto bytes=token_.text;
      auto parsed=std::from_chars(bytes.data(),bytes.data()+bytes.size(),value);
      if(parsed.ec!=std::errc{}||parsed.ptr!=bytes.data()+bytes.size())
        fail("invalid i64 literal");
      next();return add(Kind::Constant,value);
    }
    if (name_start(token_.text)) {
      std::string name=identifier();
      const auto binding=std::find_if(payload_bindings_.rbegin(),payload_bindings_.rend(),
          [&](const auto& entry){return entry.first==name;});
      const auto receiver=receivers_.find(name);
      if (receiver!=receivers_.end() && binding==payload_bindings_.rend() && token_.text==".") {
        next();
        name=receiver->second+"."+identifier();
        if(token_.text!="(") fail("unknown field");
      } else if (take(".")) {
        if(name!="Integer")fail("unsupported qualified callable");
        if(binding!=payload_bindings_.rend() || int_locals_.contains(name) ||
           (local_source_>=0 && name==local_name_) ||
           std::find(current_->parameters.begin(),current_->parameters.end(),name)!=current_->parameters.end())
          fail("Integer intrinsic is shadowed");
        Kind op=Kind::Remainder;
        if(take("mod")) op=Kind::Modulus;
        else if(take("div_trunc")) op=Kind::Div;
        else expect("rem");
        expect("(");
        const int lhs=expr(d+1); expect(",");
        const int rhs=expr(d+1); expect(")");
        require_integer(lhs); require_integer(rhs);
        return add(op,0,{}, {lhs,rhs});
      }
      if (!take("(")) {
        if(binding!=payload_bindings_.rend()) {
          const auto kind=current_->nodes.at(static_cast<std::size_t>(binding->second)).kind;
          const bool result=kind==Kind::Trap||kind==Kind::ResultCall||kind==Kind::Ok;
          return add(result?Kind::ResultPayload:Kind::OptionPayload,binding->second);
        }
        if(const auto local=int_locals_.find(name);local!=int_locals_.end()) {
          const int stored=add(Kind::IntLocal,local->second.source);
          if(local->second.boolean) {
            const int one=add(Kind::Constant,1);
            return add(Kind::Equal,0,{}, {stored,one});
          }
          return stored;
        }
        if(local_source_>=0 && name==local_name_)
          return add(Kind::Local,local_source_);
        auto& params=current_->parameters;
        auto found=std::find(params.begin(),params.end(),name);
        if(found==params.end())fail("unknown parameter");
        const auto i=static_cast<std::size_t>(found-params.begin());
        return add(bool_formal(*current_,i)?Kind::BoolParameter:Kind::Parameter,static_cast<std::int64_t>(i));
      }
      if(binding!=payload_bindings_.rend())fail("Option payload is not callable");
      if(int_locals_.contains(name))fail("immutable int local is not callable");
      if(local_source_>=0 && name==local_name_)
        fail("scalar Result local is not callable");
      std::vector<int> args;
      std::vector<std::string> labels;
      bool named=false;
      if (token_.text!=")") {
        do {
          std::string label;
          if(name_start(token_.text)) {
            const auto separator=peek_next();
            if(separator==":" || separator=="=") {
              label=identifier();
              if(take(":")) {
                if(token_.text=="=")fail("Pair expressions are unsupported in scalar call arguments");
              } else expect("=");
              named=true;
            }
          }
          if(named&&label.empty())fail("positional argument cannot follow named argument");
          const int arg=expr(d+1); args.push_back(arg);
          labels.push_back(std::move(label));
          if(args.size()>kInternalArgs)fail("call argument budget exceeded");
          if(!take(","))break;
        }while(true);
      }
      expect(")");
      // Xor is the named Boolean operation, never an infix ^^ alias.
      // Do not hijack ordinary i64 callables. The verifier independently
      // rejects intrinsic binding if a source function/formal shadows Xor.
      if(name=="Xor" && std::any_of(args.begin(),args.end(),
                                    [&](int arg){return is_boolean(arg);})) {
        if(named)fail("named Boolean intrinsic actuals are unsupported");
        if(args.size()!=2) fail("Boolean Xor requires two bool operands");
        if(!is_boolean(args[0])||!is_boolean(args[1]))
          fail("Boolean Xor requires two bool operands");
        return add(Kind::BooleanXor,0,{},std::move(args));
      }
      // Argument types are checked after target resolution and named-slot binding.
      const auto found=names_.find(name);
      const bool bool_target=found!=names_.end() &&
          module_.functions.at(static_cast<std::size_t>(found->second)).returns_bool;
      std::vector<std::int64_t> immediates;
      // Only remove freshly parsed, owned literal leaves at the vector tail.
      // Named actuals and every nonliteral expression retain their old shape.
      if(compact_chains_ && !named) {
        while(!args.empty() && args.back()==static_cast<int>(current_->nodes.size())-1 &&
              current_->nodes.back().kind==Kind::Constant) {
          immediates.push_back(current_->nodes.back().value);
          current_->nodes.pop_back();
          args.pop_back();
          --node_count_;
        }
        std::reverse(immediates.begin(),immediates.end());
      }
      const int id=add(bool_target?Kind::BoolCall:Kind::Call,0,name,std::move(args));
      auto& call=current_->nodes.at(static_cast<std::size_t>(id));
      call.trailing_immediates=std::move(immediates);
      if(named)call.actual_labels=std::move(labels);
      return id;
    }
    fail("expected callable expression");
  }
};

// Host reference only: distinguish the two admitted guest ordinary errors
// from depth, budget, verifier, or host allocation failures.
struct ArithmeticFailure final : std::runtime_error {
  ArithmeticStatus status;
  ArithmeticFailure(ArithmeticStatus s,const char* message)
    :std::runtime_error(message),status(s) {}
};
std::int64_t checked(Kind k,std::int64_t a,std::int64_t b) {
  std::int64_t out=0;
  switch(k) {
    case Kind::Add:
      if(__builtin_add_overflow(a,b,&out))throw ArithmeticFailure(ArithmeticStatus::Overflow,"i64 add overflow");
      return out;
    case Kind::Sub:
      if(__builtin_sub_overflow(a,b,&out))throw ArithmeticFailure(ArithmeticStatus::Overflow,"i64 sub overflow");
      return out;
    case Kind::Mul:
      if(__builtin_mul_overflow(a,b,&out))throw ArithmeticFailure(ArithmeticStatus::Overflow,"i64 mul overflow");
      return out;
    case Kind::IntegerXor: return a^b;
    case Kind::IntegerAnd: return a&b;
    case Kind::ShiftLeft: case Kind::ShiftLogicalRight: case Kind::ShiftArithmeticRight: {
      if(b<0 || b>=64) throw ArithmeticFailure(ArithmeticStatus::InvalidShiftDistance,"invalid i64 shift distance");
      const auto distance=static_cast<unsigned>(b);
      const auto bits=static_cast<std::uint64_t>(a);
      if(distance==0) return a;
      if(k==Kind::ShiftLeft) return std::bit_cast<std::int64_t>(bits<<distance);
      auto result=bits>>distance;
      if(k==Kind::ShiftArithmeticRight && a<0)
        result|=(~std::uint64_t{0})<<(64-distance);
      return std::bit_cast<std::int64_t>(result);
    }
    case Kind::Div:
      if(b==0) throw ArithmeticFailure(ArithmeticStatus::DivisionByZero,"i64 division by zero");
      if(a==std::numeric_limits<std::int64_t>::min() && b==-1)
        throw ArithmeticFailure(ArithmeticStatus::Overflow,"i64 division overflow");
      return a/b;
    case Kind::Remainder: case Kind::Modulus: {
      if(b==0) throw ArithmeticFailure(ArithmeticStatus::DivisionByZero,"i64 remainder by zero");
      // Avoid signed MIN/-1 and never compute abs(MIN).
      if(b==-1) return 0;
      const auto r=a%b;
      if(k==Kind::Modulus && r<0) return b>0?r+b:r-b;
      return r;
    }
    case Kind::Less: return a<b;
    case Kind::LessEqual: return a<=b;
    case Kind::Greater: return a>b;
    case Kind::GreaterEqual: return a>=b;
    case Kind::Equal: return a==b;
    case Kind::NotEqual: case Kind::BooleanXor: return a!=b;
    default: throw std::runtime_error("invalid binary callable opcode");
  }
}
struct ResultFailure { ArithmeticStatus status; };
struct EvalFrame {
  std::int64_t value=0;
  std::map<int,std::int64_t> payloads;
};
struct Evaluator {
  const Module& m;
  std::size_t remaining=kMaxEvalSteps;
  std::int64_t evaluate(std::size_t id,std::span<const std::int64_t> args,std::size_t depth) {
    if (depth>=kMaxStackDepth)throw std::runtime_error("call depth exceeded");
    const auto& f=m.functions.at(id);
    if(args.size()!=f.parameters.size())throw std::runtime_error("runtime argument count mismatch");
    for(std::size_t i=0;i<args.size();++i)
      if(bool_formal(f,i)&&args[i]!=0&&args[i]!=1)throw std::runtime_error("noncanonical Boolean argument");
    EvalFrame local;
    return visit(f,f.result,args,depth,local);
  }
  ArithmeticResult evaluate_result(std::size_t id,std::span<const std::int64_t> args,std::size_t depth) {
    try { return {evaluate(id,args,depth),ArithmeticStatus::Ok}; }
    catch(const ResultFailure& f) { return {0,f.status}; }
  }
  ScalarOption evaluate_option(std::size_t id,std::span<const std::int64_t> args,std::size_t depth) {
    if(depth>=kMaxStackDepth)throw std::runtime_error("call depth exceeded");
    const auto& fn=m.functions.at(id);
    if(args.size()!=fn.parameters.size())throw std::runtime_error("runtime argument count mismatch");
    for(std::size_t i=0;i<args.size();++i)
      if(bool_formal(fn,i)&&args[i]!=0&&args[i]!=1)throw std::runtime_error("noncanonical Boolean argument");
    EvalFrame local;
    return option_visit(fn,fn.result,args,depth,local);
  }
  ScalarOption option_visit(const Function& fn,int id,std::span<const std::int64_t> args,
                            std::size_t depth,EvalFrame& local) {
    if(remaining--==0)throw std::runtime_error("callable execution budget exceeded");
    const auto& n=fn.nodes.at(static_cast<std::size_t>(id));
    if(n.kind==Kind::None)return {0,0};
    if(n.kind==Kind::Some)return {visit(fn,n.children[0],args,depth,local),1};
    if(n.kind==Kind::OptionBindInt) {
      const auto value=visit(fn,n.children[0],args,depth,local);
      local.payloads.emplace(n.children[0],value);
      const auto result=option_visit(fn,n.children[1],args,depth,local);
      local.payloads.erase(n.children[0]);
      return result;
    }
    if(n.kind==Kind::OptionIf) {
      const auto pred=visit(fn,n.children[0],args,depth,local);
      return option_visit(fn,n.children[pred?1u:2u],args,depth,local);
    }
    if(n.kind==Kind::OptionCall) {
      std::vector<std::int64_t> source_vals;
      for(int child:n.children) source_vals.push_back(visit(fn,child,args,depth,local));
      for(const auto literal:n.trailing_immediates) {
        if(remaining--==0)throw std::runtime_error("callable execution budget exceeded");
        source_vals.push_back(literal);
      }
      std::vector<std::int64_t> vals;
      for(std::size_t i=0;i<source_vals.size();++i)vals.push_back(source_vals.at(source_for_formal(n,i)));
      return evaluate_option(static_cast<std::size_t>(n.callee),vals,depth+1);
    }
    throw std::runtime_error("invalid scalar Option opcode");
  }
  std::int64_t visit(const Function& fn,int id,std::span<const std::int64_t> args,
                     std::size_t depth,EvalFrame& local) {
    if (remaining--==0)throw std::runtime_error("callable execution budget exceeded");
    const auto& n=fn.nodes.at(static_cast<std::size_t>(id));
    if(n.kind==Kind::Constant||n.kind==Kind::Boolean)return n.value;
    if(n.kind==Kind::Trap) {
      try { return visit(fn,n.children[0],args,depth,local); }
      catch(const ArithmeticFailure& f) { throw ResultFailure{f.status}; }
    }
    if(n.kind==Kind::Ok)return visit(fn,n.children[0],args,depth,local);
    if(n.kind==Kind::Local)return local.value;
    if(n.kind==Kind::IntLocal)return local.payloads.at(static_cast<int>(n.value));
    if(n.kind==Kind::BindSeq) {
      for(std::size_t i=0;i+1<n.children.size();++i) {
        // Same work charge and evaluation order as nested BindInt nodes.
        if(i!=0 && remaining--==0)throw std::runtime_error("callable execution budget exceeded");
        const auto value=visit(fn,n.children[i],args,depth,local);
        local.payloads.emplace(n.children[i],value);
      }
      const auto result=visit(fn,n.children.back(),args,depth,local);
      for(std::size_t i=n.children.size()-1;i>0;--i) local.payloads.erase(n.children[i-1]);
      return result;
    }
    if(n.kind==Kind::BindInt) {
      const auto value=visit(fn,n.children[0],args,depth,local);
      local.payloads.emplace(n.children[0],value);
      const auto result=visit(fn,n.children[1],args,depth,local);
      local.payloads.erase(n.children[0]);
      return result;
    }
    if(n.kind==Kind::OptionPayload||n.kind==Kind::ResultPayload)
      return local.payloads.at(static_cast<int>(n.value));
    if(n.kind==Kind::ResultMatch) {
      std::int64_t subject=0;
      bool error=false;
      // Only the subject's Result variant is caught; arm effects escape.
      try { subject=visit(fn,n.children[0],args,depth,local); }
      catch(const ResultFailure&) { error=true; }
      if(error)return visit(fn,n.children[2],args,depth,local);
      local.payloads.emplace(n.children[0],subject);
      const auto value=visit(fn,n.children[1],args,depth,local);
      local.payloads.erase(n.children[0]);
      return value;
    }
    if(n.kind==Kind::OptionMatch) {
      const auto subject=option_visit(fn,n.children[0],args,depth,local);
      if(subject.tag==0)return visit(fn,n.children[2],args,depth,local);
      local.payloads.emplace(n.children[0],subject.value);
      const auto value=visit(fn,n.children[1],args,depth,local);
      local.payloads.erase(n.children[0]);
      return value;
    }
    if(n.kind==Kind::BindResult) {
      local.value=visit(fn,n.children[0],args,depth,local);
      return visit(fn,n.children[1],args,depth,local);
    }
    if(n.kind==Kind::AddChain||n.kind==Kind::AndChain) {
      // A left-associated binary spine charges all operator visits before
      // its leftmost operand. Preserve the same interpreter budget order.
      for(std::size_t i=2;i<n.children.size();++i)
        if(remaining--==0)throw std::runtime_error("callable execution budget exceeded");
      auto value=visit(fn,n.children[0],args,depth,local);
      for(std::size_t i=1;i<n.children.size();++i) {
        if(n.kind==Kind::AndChain && !value) return 0;
        const auto next=visit(fn,n.children[i],args,depth,local);
        value=n.kind==Kind::AddChain?checked(Kind::Add,value,next):next;
      }
      return value;
    }
    if(n.kind==Kind::Not)return !visit(fn,n.children[0],args,depth,local);
    if(n.kind==Kind::And) {
      if(!visit(fn,n.children[0],args,depth,local)) return 0;
      return visit(fn,n.children[1],args,depth,local);
    }
    if(n.kind==Kind::Or) {
      if(visit(fn,n.children[0],args,depth,local)) return 1;
      return visit(fn,n.children[1],args,depth,local);
    }
    if(n.kind==Kind::Parameter||n.kind==Kind::BoolParameter)return args[static_cast<std::size_t>(n.value)];
    if(n.kind==Kind::ConditionalReturn||n.kind==Kind::BoolConditionalReturn) {
      const auto operand=visit(fn,n.children[0],args,depth,local);
      bool approved=n.children.size()==2 && operand!=0;
      for(std::size_t i=2;i<n.children.size();++i)
        approved=approved||operand==fn.nodes.at(static_cast<std::size_t>(n.children[i])).value;
      return approved?operand:visit(fn,n.children[1],args,depth,local);
    }
    if(n.kind==Kind::If||n.kind==Kind::BoolIf||n.kind==Kind::Ternary) {
      const auto pred=visit(fn,n.children[0],args,depth,local);
      return visit(fn,n.children[pred ? 1u:2u],args,depth,local);
    }
    if(n.kind==Kind::Call || n.kind==Kind::ResultCall || n.kind==Kind::BoolCall) {
      std::vector<std::int64_t> source_vals;
      for (int arg:n.children)source_vals.push_back(visit(fn,arg,args,depth,local));
      for(const auto literal:n.trailing_immediates) {
        if(remaining--==0)throw std::runtime_error("callable execution budget exceeded");
        source_vals.push_back(literal);
      }
      std::vector<std::int64_t> vals;
      for(std::size_t i=0;i<source_vals.size();++i)vals.push_back(source_vals.at(source_for_formal(n,i)));
      if(n.kind==Kind::ResultCall) {
        const auto result=evaluate_result(static_cast<std::size_t>(n.callee),vals,depth+1);
        if(result.status!=ArithmeticStatus::Ok) throw ResultFailure{result.status};
        return result.value;
      }
      return evaluate(static_cast<std::size_t>(n.callee),vals,depth+1);
    }
    const auto a=visit(fn,n.children.at(0),args,depth,local);
    const auto b=visit(fn,n.children.at(1),args,depth,local);
    return checked(n.kind,a,b);
  }
};

const char* argument_reg(std::size_t i) {
  constexpr const char* regs[]={"%rdi","%rsi","%rdx","%rcx"};
  return regs[i];
}
struct Native {
  const Module& program;
  bool partitioned=false;
  bool direct_fuel=false;
  explicit Native(const Module& module,bool split=false) : program(module),partitioned(split) {}
  std::string symbol(std::size_t index) const {
    if(!partitioned)return ".Lores_fn_"+std::to_string(index);
    const auto& name=program.functions.at(index).name;
    constexpr char hex[]="0123456789abcdef";
    std::string result="atto_forge_decl_";
    for(char raw:name){
      const auto b=static_cast<unsigned char>(raw);
      result+=hex[b>>4];result+=hex[b&15];
    }
    return result;
  }
  std::ostringstream out;
  std::size_t label=0;
  std::string effect_target=".Lores_return_effect";
  std::string variant_target=".Lores_return_variant";
  std::string value_slot(int id) const {
    return "-"+std::to_string(8u*(static_cast<std::size_t>(id)+kInternalArgs+2u))+"(%rbp)";
  }
  std::string parameter_slot(int id) const {
    return "-"+std::to_string(8u*(static_cast<std::size_t>(id)+1u))+"(%rbp)";
  }
  // Restrict table lowering to verified method calls with identical,
  // positional, side-effect-free inputs. Other branches stay lazy.
  bool closed_pair(const Function& fn,const Node& a,const Node& b) const {
    if (partitioned || a.kind!=Kind::Call || b.kind!=Kind::Call ||
        a.name.find('.')==std::string::npos || b.name.find('.')==std::string::npos ||
        !a.actual_labels.empty() || !b.actual_labels.empty() ||
        !a.formal_sources.empty() || !b.formal_sources.empty() ||
        !a.trailing_immediates.empty() || !b.trailing_immediates.empty() ||
        a.children.size()!=b.children.size()) return false;
    for (std::size_t i=0;i<a.children.size();++i) {
      const auto& x=fn.nodes.at(static_cast<std::size_t>(a.children[i]));
      const auto& y=fn.nodes.at(static_cast<std::size_t>(b.children[i]));
      if ((x.kind!=Kind::IntLocal && x.kind!=Kind::Constant) ||
          x.kind!=y.kind || x.value!=y.value) return false;
    }
    return true;
  }
  bool emit_dispatch(const Function& fn,int index) {
    const auto node=[&](int id) -> const Node& {return fn.nodes.at(static_cast<std::size_t>(id));};
    const Node* branch=&node(index);
    const int first=branch->children[1];
    if (node(first).kind!=Kind::Call) return false;
    std::vector<int> conditions,callees;
    while (branch->kind==Kind::If) {
      const auto& test=node(branch->children[0]);
      const auto& arm=node(branch->children[1]);
      if (conditions.size()>=kReceiverChoices-1 || test.kind!=Kind::Equal ||
          node(test.children[0]).kind!=Kind::Parameter || node(test.children[0]).value!=0 ||
          node(test.children[1]).kind!=Kind::Constant || !closed_pair(fn,node(first),arm))
        return false;
      conditions.push_back(branch->children[0]);
      callees.push_back(arm.callee);
      branch=&node(branch->children[2]);
    }
    if (!closed_pair(fn,node(first),*branch)) return false;
    callees.push_back(branch->callee);
    // Save only compiler-generated in-range indices across argument setup.
    const auto tag=label++;
    for (std::size_t i=0;i<conditions.size();++i) {
      emit_node(fn,conditions[i]);
      out<<"  testq %rax, %rax\n  movq $"<<i<<", "<<value_slot(index)
         <<"\n  jne .Lores_selected_"<<tag<<"\n";
    }
    out<<"  movq $"<<conditions.size()<<", "<<value_slot(index)
       <<"\n.Lores_selected_"<<tag<<":\n";
    emit_node(fn,first,index,&callees);
    return true;
  }
  void emit_node(const Function& fn,int index,int selector_slot=-1,
                 const std::vector<int>* callees=nullptr) {
    const auto& n=fn.nodes.at(static_cast<std::size_t>(index));
    if(direct_fuel)out<<"  testq %r12, %r12\n  je .Lores_budget\n  decq %r12\n";
    if(n.kind==Kind::Constant||n.kind==Kind::Boolean) {
      out<<"  movabsq $"<<n.value<<", %rax\n";
    } else if(n.kind==Kind::Parameter||n.kind==Kind::BoolParameter) {
      out<<"  movq "<<parameter_slot(static_cast<int>(n.value))<<", %rax\n";
    } else if(n.kind==Kind::Some||n.kind==Kind::Ok) {
      emit_node(fn,n.children[0]);
      out<<(n.kind==Kind::Some?"  movl $1, %edx\n":"  xorl %edx, %edx\n");
    } else if(n.kind==Kind::None) {
      out<<"  xorl %eax, %eax\n  xorl %edx, %edx\n";
    } else if(n.kind==Kind::OptionMatch) {
      const auto tag=label++;
      emit_node(fn,n.children[0]);
      out<<"  testq %rdx, %rdx\n  je .Lores_option_none_"<<tag<<"\n";
      emit_node(fn,n.children[1]);
      out<<"  jmp .Lores_option_end_"<<tag<<"\n"
         <<".Lores_option_none_"<<tag<<":\n";
      emit_node(fn,n.children[2]);
      out<<".Lores_option_end_"<<tag<<":\n";
    } else if(n.kind==Kind::ResultMatch) {
      const auto tag=label++;
      const auto old_target=variant_target;
      const auto failure=".Lores_result_err_"+std::to_string(tag);
      variant_target=failure;
      emit_node(fn,n.children[0]);
      variant_target=old_target;
      out<<"  testq %rdx, %rdx\n  jne "<<failure<<"\n";
      emit_node(fn,n.children[1]);
      out<<"  jmp .Lores_result_end_"<<tag<<"\n"
         <<failure<<":\n  xorl %r9d, %r9d\n";
      emit_node(fn,n.children[2]);
      out<<".Lores_result_end_"<<tag<<":\n";
    } else if(n.kind==Kind::Local||n.kind==Kind::IntLocal||n.kind==Kind::OptionPayload||n.kind==Kind::ResultPayload) {
      out<<"  movq "<<value_slot(static_cast<int>(n.value))<<", %rax\n";
    } else if(n.kind==Kind::BindSeq) {
      for(int child:n.children)emit_node(fn,child);
    } else if(n.kind==Kind::BindResult||n.kind==Kind::BindInt||n.kind==Kind::OptionBindInt) {
      emit_node(fn,n.children[0]);
      emit_node(fn,n.children[1]);
    } else if(n.kind==Kind::Trap) {
      // Ordinary throws are captured here, not at every function return.
      // A ResultCall's Err follows the variant-return path independently.
      const auto old_target=effect_target;
      const auto tag=label++;
      const auto handler=".Lores_trap_effect_"+std::to_string(tag);
      effect_target=handler;
      emit_node(fn,n.children[0]);
      effect_target=old_target;
      out<<"  xorl %edx, %edx\n  jmp .Lores_trap_end_"<<tag<<"\n"
         <<handler<<":\n  movq %r9, %rdx\n  jmp "<<variant_target<<"\n"
         <<".Lores_trap_end_"<<tag<<":\n";
    } else if(n.kind==Kind::Not) {
      emit_node(fn,n.children[0]);
      out<<"  xorq $1, %rax\n";
    } else if(n.kind==Kind::AddChain) {
      // The chain owns its operands, and its own stack slot is the running
      // accumulator. A later call cannot clobber it. Check each prefix sum.
      emit_node(fn,n.children[0]);
      out<<"  movq %rax, "<<value_slot(index)<<"\n";
      for(std::size_t i=1;i<n.children.size();++i) {
        emit_node(fn,n.children[i]);
        out<<"  movq "<<value_slot(index)<<", %rax\n"
           <<"  addq "<<value_slot(n.children[i])<<", %rax\n"
           <<"  movl $"<<static_cast<std::uint64_t>(ArithmeticStatus::Overflow)<<", %r9d\n"
           <<"  jo "<<effect_target<<"\n"
           <<"  movq %rax, "<<value_slot(index)<<"\n";
      }
    } else if(n.kind==Kind::AndChain) {
      const auto tag=label++;
      emit_node(fn,n.children[0]);
      for(std::size_t i=1;i<n.children.size();++i) {
        out<<"  cmpq $0, %rax\n  je .Lores_logical_end_"<<tag<<"\n";
        emit_node(fn,n.children[i]);
      }
      out<<".Lores_logical_end_"<<tag<<":\n";
    } else if(n.kind==Kind::And||n.kind==Kind::Or) {
      const auto tag=label++;
      emit_node(fn,n.children[0]);
      out<<"  cmpq $0, %rax\n  "<<(n.kind==Kind::And?"je":"jne")
         <<" .Lores_logical_end_"<<tag<<"\n";
      emit_node(fn,n.children[1]);
      out<<".Lores_logical_end_"<<tag<<":\n";
    } else if(n.kind==Kind::ConditionalReturn||n.kind==Kind::BoolConditionalReturn) {
      const auto tag=label++;
      emit_node(fn,n.children[0]);
      if(n.children.size()==2) {
        out<<"  testq %rax, %rax\n  jne .Lores_cond_return_"<<tag<<"\n";
      } else {
        for(std::size_t i=2;i<n.children.size();++i) {
          const auto selector=fn.nodes.at(static_cast<std::size_t>(n.children[i])).value;
          out<<"  movabsq $"<<selector<<", %r10\n  cmpq %r10, %rax\n  je .Lores_cond_return_"<<tag<<"\n";
        }
      }
      emit_node(fn,n.children[1]);
      out<<".Lores_cond_return_"<<tag<<":\n";
    } else if(n.kind==Kind::If||n.kind==Kind::BoolIf||n.kind==Kind::Ternary||n.kind==Kind::OptionIf) {
      if (n.kind!=Kind::If || !emit_dispatch(fn,index)) {
        const auto tag=label++;
        emit_node(fn,n.children[0]);
        out<<"  cmpq $0, %rax\n  je .Lores_else_"<<tag<<"\n";
        emit_node(fn,n.children[1]);
        out<<"  jmp .Lores_end_"<<tag<<"\n"
           <<".Lores_else_"<<tag<<":\n";
        emit_node(fn,n.children[2]);
        out<<".Lores_end_"<<tag<<":\n";
      }
    } else if(n.kind==Kind::Call||n.kind==Kind::ResultCall||n.kind==Kind::OptionCall||n.kind==Kind::BoolCall) {
      for (int child:n.children)emit_node(fn,child);
      // All expressions were evaluated before touching outgoing stack slots.
      // r8 remains the depth counter and r9 the effect status. Extra private
      // arguments occupy a 16-byte-aligned caller-owned stack area.
      const auto count=actual_count(n);
      const auto extra=count>kEntryArgs?count-kEntryArgs:0u;
      const auto stack_bytes=((extra*8u+15u)/16u)*16u;
      if(stack_bytes)out<<"  subq $"<<stack_bytes<<", %rsp\n";
      const auto load_actual=[&](std::size_t formal,const char* reg) {
        const auto source=source_for_formal(n,formal);
        if(source<n.children.size())out<<"  movq "<<value_slot(n.children[source])<<", "<<reg<<"\n";
        else out<<"  movabsq $"<<n.trailing_immediates.at(source-n.children.size())<<", "<<reg<<"\n";
      };
      for(std::size_t i=kEntryArgs;i<count;++i) {
        load_actual(i,"%rax");
        out<<"  movq %rax, "<<(i-kEntryArgs)*8u<<"(%rsp)\n";
      }
      for (std::size_t i=0;i<std::min(count,kEntryArgs);++i)
        load_actual(i,argument_reg(i));
      out<<"  movq -72(%rbp), %r8\n  addq $1, %r8\n";
      const auto primary=symbol(static_cast<std::size_t>(n.callee));
      if (!callees) {
        out<<"  call "<<primary<<"\n";
      } else {
        const auto table=".Lores_vslot_"+std::to_string(label++);
        out<<"  .pushsection .rodata\n  .p2align 2\n"<<table<<":\n";
        for (const int callee : *callees)
          out<<"  .long "<<symbol(static_cast<std::size_t>(callee))<<" - "<<table<<"\n";
        out<<"  .popsection\n  movq "<<value_slot(selector_slot)<<", %rax\n"
           <<"  leaq "<<table<<"(%rip), %r11\n  movslq (%r11,%rax,4), %rax\n"
           <<"  addq %r11, %rax\n  call *%rax\n";
      }
      if(stack_bytes)out<<"  addq $"<<stack_bytes<<", %rsp\n";
      out<<"  testq %r9, %r9\n  jne "<<effect_target<<"\n";
      if(n.kind==Kind::ResultCall)
        out<<"  testq %rdx, %rdx\n  jne "<<variant_target<<"\n";
    } else if(n.kind==Kind::ShiftLeft||n.kind==Kind::ShiftLogicalRight||n.kind==Kind::ShiftArithmeticRight) {
      // Evaluate operands once in source order; reject invalid distances
      // before the hardware's count masking can silently change semantics.
      emit_node(fn,n.children[0]);
      emit_node(fn,n.children[1]);
      out<<"  movq "<<value_slot(n.children[1])<<", %rcx\n"
         <<"  movl $"<<static_cast<std::uint64_t>(ArithmeticStatus::InvalidShiftDistance)<<", %r9d\n"
         <<"  cmpq $64, %rcx\n  jae "<<effect_target<<"\n"
         <<"  movq "<<value_slot(n.children[0])<<", %rax\n"
         <<"  "<<(n.kind==Kind::ShiftLeft?"shlq":n.kind==Kind::ShiftLogicalRight?"shrq":"sarq")<<" %cl, %rax\n";
    } else if(n.kind==Kind::Remainder||n.kind==Kind::Modulus) {
      emit_node(fn,n.children[0]);
      emit_node(fn,n.children[1]);
      const auto tag=label++;
      out<<"  movq "<<value_slot(n.children[1])<<", %r11\n"
         <<"  movl $"<<static_cast<std::uint64_t>(ArithmeticStatus::DivisionByZero)<<", %r9d\n"
         <<"  testq %r11, %r11\n  je "<<effect_target<<"\n"
         <<"  cmpq $-1, %r11\n  jne .Lores_rem_safe_"<<tag<<"\n"
         <<"  xorl %eax, %eax\n  jmp .Lores_rem_done_"<<tag<<"\n"
         <<".Lores_rem_safe_"<<tag<<":\n  movq "<<value_slot(n.children[0])<<", %rax\n"
         <<"  cqto\n  idivq %r11\n  movq %rdx, %rax\n"
         <<".Lores_rem_done_"<<tag<<":\n";
      // Normalize only negative remainders. Both operations fit signed i64,
      // including when the divisor is MIN.
      if(n.kind==Kind::Modulus) {
        out<<"  testq %rax, %rax\n  jns .Lores_mod_done_"<<tag<<"\n"
           <<"  testq %r11, %r11\n  js .Lores_mod_negative_divisor_"<<tag<<"\n"
           <<"  addq %r11, %rax\n  jmp .Lores_mod_done_"<<tag<<"\n"
           <<".Lores_mod_negative_divisor_"<<tag<<":\n  subq %r11, %rax\n"
           <<".Lores_mod_done_"<<tag<<":\n";
      }
    } else if(n.kind==Kind::Div) {
      emit_node(fn,n.children[0]);
      emit_node(fn,n.children[1]);
      const auto tag=label++;
      out<<"  movq "<<value_slot(n.children[1])<<", %r11\n"
         <<"  movl $"<<static_cast<std::uint64_t>(ArithmeticStatus::DivisionByZero)<<", %r9d\n"
         <<"  testq %r11, %r11\n  je "<<effect_target<<"\n"
         <<"  movq "<<value_slot(n.children[0])<<", %rax\n"
         <<"  cmpq $-1, %r11\n  jne .Lores_div_safe_"<<tag<<"\n"
         <<"  movabsq $-9223372036854775808, %r10\n"
         <<"  movl $"<<static_cast<std::uint64_t>(ArithmeticStatus::Overflow)<<", %r9d\n"
         <<"  cmpq %r10, %rax\n  je "<<effect_target<<"\n"
         <<".Lores_div_safe_"<<tag<<":\n  cqto\n  idivq %r11\n";
    } else {
      emit_node(fn,n.children[0]);
      emit_node(fn,n.children[1]);
      out<<"  movq "<<value_slot(n.children[0])<<", %rax\n";
      switch(n.kind) {
        case Kind::Add: out<<"  addq ";break;
        case Kind::Sub: out<<"  subq ";break;
        case Kind::Mul: out<<"  imulq ";break;
        case Kind::IntegerXor: out<<"  xorq ";break;
        case Kind::IntegerAnd: out<<"  andq ";break;
        default: out<<"  cmpq ";break;
      }
      out<<value_slot(n.children[1])<<", %rax\n";
      if(n.kind==Kind::Add||n.kind==Kind::Sub||n.kind==Kind::Mul) {
        out<<"  movl $"<<static_cast<std::uint64_t>(ArithmeticStatus::Overflow)<<", %r9d\n"
           <<"  jo "<<effect_target<<"\n";
      } else if(n.kind!=Kind::IntegerXor&&n.kind!=Kind::IntegerAnd) {
        const char* cc="e";
        switch(n.kind) {
          case Kind::Less: cc="l";break;
          case Kind::LessEqual: cc="le";break;
          case Kind::Greater: cc="g";break;
          case Kind::GreaterEqual: cc="ge";break;
          case Kind::Equal: cc="e";break;
          case Kind::NotEqual: case Kind::BooleanXor: cc="ne";break;
          default: throw std::runtime_error("invalid native comparison");
        }
        out<<"  set"<<cc<<" %al\n  movzbq %al, %rax\n";
      }
    }
    out<<"  movq %rax, "<<value_slot(index)<<"\n";
  }
  void emit_entry() {
    // Keep the historic scalar entry's terminal fault behavior, and expose
    // an explicit value/status entry for the new checked ABI. Internal calls
    // always use the checked convention and propagate arithmetic failures.
    const bool result_entry=program.functions.at(static_cast<std::size_t>(program.entry)).returns_scalar_result;
    const bool option_entry=program.functions.at(static_cast<std::size_t>(program.entry)).returns_scalar_option;
    const char* entry_symbol=option_entry?"oresforge_entry_option":
        (result_entry?"oresforge_entry_result":"oresforge_entry_checked");
    out<<".text\n";
    if(!result_entry && !option_entry) out<<".globl oresforge_entry\n.type oresforge_entry, @function\n"
       <<"oresforge_entry:\n  subq $8, %rsp\n  call oresforge_entry_checked\n"
       <<"  addq $8, %rsp\n  testq %rdx, %rdx\n  jne .Lores_legacy_fault\n  ret\n"
       <<".size oresforge_entry, .-oresforge_entry\n";
    out<<".globl "<<entry_symbol<<"\n.type "<<entry_symbol<<", @function\n"
       <<entry_symbol<<":\n  subq $8, %rsp\n  xorl %r8d, %r8d\n"
       <<"  call "<<symbol(static_cast<std::size_t>(program.entry))<<"\n  addq $8, %rsp\n"
       <<"  testq %r9, %r9\n";
    if(result_entry||option_entry) out<<"  jne .Lores_legacy_fault\n";
    else out<<"  je .Lores_scalar_entry_ok\n  movq %r9, %rdx\n.Lores_scalar_entry_ok:\n";
    out<<"  ret\n.size "<<entry_symbol<<", .-"<<entry_symbol<<"\n";
    // SysV C inspection entry: void entry_effect(out*, arg0..arg3).
    // Shift incoming arguments left, preserve out pointer across the call.
    out<<".globl oresforge_entry_effect\n.type oresforge_entry_effect, @function\n"
       <<"oresforge_entry_effect:\n  pushq %rdi\n"
       <<"  movq %rsi, %rdi\n  movq %rdx, %rsi\n"
       <<"  movq %rcx, %rdx\n  movq %r8, %rcx\n  xorl %r8d, %r8d\n"
       <<"  call "<<symbol(static_cast<std::size_t>(program.entry))<<"\n  popq %r10\n"
       <<"  movq %rax, 0(%r10)\n  movq %rdx, 8(%r10)\n  movq %r9, 16(%r10)\n  ret\n"
       <<".size oresforge_entry_effect, .-oresforge_entry_effect\n";
  }
  void emit_function(std::size_t i) {
      const auto& fn=program.functions[i];
      const std::size_t slots=kInternalArgs+1u+fn.nodes.size();
      const std::size_t bytes=((slots*8u+15u)/16u)*16u;
      if(partitioned)out<<".globl "<<symbol(i)<<"\n.hidden "<<symbol(i)<<"\n.type "<<symbol(i)<<", @function\n";
      out<<symbol(i)<<":\n";
      // Class implementations can be indirect targets on CET/IBT hosts.
      if (!partitioned && fn.name.find('.')!=std::string::npos) out<<"  endbr64\n";
      out<<"  cmpq $"<<kMaxStackDepth<<", %r8\n"
         <<"  jae .Lores_depth\n"
         <<"  pushq %rbp\n  movq %rsp, %rbp\n"
         <<"  subq $"<<bytes<<", %rsp\n";
      for (std::size_t arg=0;arg<std::min(fn.parameters.size(),kEntryArgs);++arg)
        out<<"  movq "<<argument_reg(arg)<<", "<<parameter_slot(static_cast<int>(arg))<<"\n";
      for (std::size_t arg=kEntryArgs;arg<fn.parameters.size();++arg)
        out<<"  movq "<<16u+(arg-kEntryArgs)*8u<<"(%rbp), %rax\n  movq %rax, "<<parameter_slot(static_cast<int>(arg))<<"\n";
      out<<"  movq %r8, -72(%rbp)\n";
      emit_node(fn,fn.result);
      if(!fn.returns_scalar_option) out<<"  xorl %edx, %edx\n";
      out<<"  xorl %r9d, %r9d\n  leave\n  ret\n";
      if(partitioned)out<<".size "<<symbol(i)<<", .-"<<symbol(i)<<"\n";
  }
  void emit_tail() {
    out<<".Lores_depth:\n  ud2\n"
       <<".Lores_legacy_fault:\n  ud2\n"
       <<".Lores_return_effect:\n  xorl %eax, %eax\n  xorl %edx, %edx\n  leave\n  ret\n"
       <<".Lores_return_variant:\n  xorl %eax, %eax\n  xorl %r9d, %r9d\n  leave\n  ret\n"
       <<".section .note.GNU-stack,\"\",@progbits\n";
  }
  // The guarded artifact exports only this entry. The host supplies the
  // trusted usable stack floor (guard area + host reserve already excluded).
  // RSP is sampled before any push or callee entry. The envelope includes
  // the legacy wrapper overhead and is conservative relative to this RSP.
  std::string build_stack_guarded(std::size_t required) {
    out<<".text\n.globl oresforge_entry_stack_checked_v1\n"
       <<".type oresforge_entry_stack_checked_v1, @function\n"
       <<"oresforge_entry_stack_checked_v1:\n"
       <<"  testq %rdi, %rdi\n  je .Lores_stack_denied\n"
       <<"  testq %rsi, %rsi\n  je .Lores_stack_denied\n"
       <<"  cmpq %rsi, %rsp\n  jb .Lores_stack_denied\n"
       <<"  movq %rsp, %rax\n  subq %rsi, %rax\n"
       <<"  cmpq $"<<required<<", %rax\n  jb .Lores_stack_denied\n"
       <<"  pushq %rdi\n  xorl %r8d, %r8d\n"
       <<"  call "<<symbol(static_cast<std::size_t>(program.entry))<<"\n"
       <<"  popq %r10\n  movq %rax, 0(%r10)\n  movq %rdx, 8(%r10)\n  movq %r9, 16(%r10)\n"
       <<"  xorl %eax, %eax\n  ret\n"
       <<".Lores_stack_denied:\n  movl $1, %eax\n  ret\n"
       <<".size oresforge_entry_stack_checked_v1, .-oresforge_entry_stack_checked_v1\n";
    for(std::size_t i=0;i<program.functions.size();++i)emit_function(i);
    emit_tail();
    return out.str();
  }
  // Qualified providers expose only this explicit scalar outcome ABI;
  // no legacy globally visible wrapper can interpose across package objects.
  std::string build_qualified_consumer(const std::map<std::string,std::string>& imports,bool portable=false) {
    out<<".text\n.globl main\n.type main, @function\nmain:\n"
       <<"  subq $8, %rsp\n  xorl %edi, %edi\n  xorl %esi, %esi\n  xorl %edx, %edx\n  xorl %ecx, %ecx\n  xorl %r8d, %r8d\n"
       <<"  call "<<symbol(static_cast<std::size_t>(program.entry))<<"\n  addq $8, %rsp\n"
       <<"  testq %r9, %r9\n  jne .Lconsumer_failed\n  testq %rdx, %rdx\n  jne .Lconsumer_failed\n  ret\n"
       <<".Lconsumer_failed:\n  movl $125, %eax\n  ret\n.size main, .-main\n";
    for(std::size_t i=0;i<program.functions.size();++i) {
      if(i==static_cast<std::size_t>(program.entry)){emit_function(i);continue;}
      const auto& name=imports.at(program.functions[i].name);
      const auto local=symbol(i);
      if(portable){
        // Shared status/out ABI: only success consumes the i64 output.
        out<<local<<":\n  subq $24, %rsp\n  movq $0, 0(%rsp)\n"
           <<"  xorl %edi, %edi\n  xorl %esi, %esi\n  xorl %edx, %edx\n  xorl %ecx, %ecx\n  movq %rsp, %r8\n"
           <<"  call "<<name<<"@PLT\n  testl %eax, %eax\n  jne "<<local<<"_portable_fail\n"
           <<"  movq 0(%rsp), %rax\n  xorl %edx, %edx\n  xorl %r9d, %r9d\n  addq $24, %rsp\n  ret\n"
           <<local<<"_portable_fail:\n  movl $65539, %r9d\n  cmpl $1, %eax\n  jne "<<local<<"_portable_not_overflow\n"
           <<"  movl $65537, %r9d\n  jmp "<<local<<"_portable_error\n"
           <<local<<"_portable_not_overflow:\n  cmpl $2, %eax\n  jne "<<local<<"_portable_error\n  movl $65538, %r9d\n"
           <<local<<"_portable_error:\n  xorl %eax, %eax\n  xorl %edx, %edx\n  addq $24, %rsp\n  ret\n";
        continue;
      }
      // SysV caller stack is 16-byte aligned at call. Initialize all
      // three outcome words; consume value only when both tag/effect are zero.
      out<<local<<":\n  subq $40, %rsp\n"
         <<"  movq $0, 0(%rsp)\n  movq $1, 8(%rsp)\n  movq $1, 16(%rsp)\n"
         <<"  movq %rsp, %rdi\n  xorl %esi, %esi\n  xorl %edx, %edx\n  xorl %ecx, %ecx\n  xorl %r8d, %r8d\n"
         <<"  call "<<name<<"@PLT\n  movq 16(%rsp), %r9\n  testq %r9, %r9\n  jne "<<local<<"_failed\n"
         <<"  cmpq $0, 8(%rsp)\n  jne "<<local<<"_bad_tag\n"
         <<"  movq 0(%rsp), %rax\n  xorl %edx, %edx\n  addq $40, %rsp\n  ret\n"
         <<local<<"_bad_tag:\n  movl $65539, %r9d\n"
         <<local<<"_failed:\n  xorl %eax, %eax\n  xorl %edx, %edx\n  addq $40, %rsp\n  ret\n";
    }
    emit_tail();
    return out.str();
  }
  std::string build_portable(std::string_view name) {
    out<<".text\n.globl "<<name<<"\n.type "<<name<<", @function\n"
       <<name<<":\n  pushq %r8\n"
       <<"  xorl %edi, %edi\n  xorl %esi, %esi\n  xorl %edx, %edx\n  xorl %ecx, %ecx\n  xorl %r8d, %r8d\n"
       <<"  call "<<symbol(static_cast<std::size_t>(program.entry))<<"\n  popq %r10\n"
       <<"  testq %r9, %r9\n  jne .Lportable_effect\n  testq %rdx, %rdx\n  jne .Lportable_invalid\n"
       <<"  movq %rax, 0(%r10)\n  xorl %eax, %eax\n  ret\n"
       <<".Lportable_effect:\n  cmpq $65537, %r9\n  je .Lportable_overflow\n  cmpq $65538, %r9\n  je .Lportable_divzero\n"
       <<".Lportable_invalid:\n  movl $3, %eax\n  ret\n.Lportable_overflow:\n  movl $1, %eax\n  ret\n"
       <<".Lportable_divzero:\n  movl $2, %eax\n  ret\n.size "<<name<<", .-"<<name<<"\n";
    for(std::size_t i=0;i<program.functions.size();++i)emit_function(i);
    emit_tail();
    return out.str();
  }
  std::string build_qualified(std::string_view name) {
    out<<".text\n.globl "<<name<<"\n.type "<<name<<", @function\n"
       <<name<<":\n  pushq %rdi\n"
       <<"  movq %rsi, %rdi\n  movq %rdx, %rsi\n"
       <<"  movq %rcx, %rdx\n  movq %r8, %rcx\n  xorl %r8d, %r8d\n"
       <<"  call "<<symbol(static_cast<std::size_t>(program.entry))<<"\n  popq %r10\n"
       <<"  movq %rax, 0(%r10)\n  movq %rdx, 8(%r10)\n  movq %r9, 16(%r10)\n  ret\n"
       <<".size "<<name<<", .-"<<name<<"\n";
    for(std::size_t i=0;i<program.functions.size();++i)emit_function(i);
    emit_tail();
    return out.str();
  }
  std::string build() {
    emit_entry();
    for(std::size_t i=0;i<program.functions.size();++i)emit_function(i);
    emit_tail();
    return out.str();
  }
};
}
Module parse(std::string_view source) {
  if (source.size()>kMaxSource)throw std::runtime_error("callable source budget exceeded");
  oresforge::source::validate_utf8(source);
  oresforge::source::reject_unlowered_topic_publish(source);
  return Parser(source).parse();
}
Module parse_compact_scalar_chains(std::string_view source) {
  if(source.size()>kMaxSource) throw std::runtime_error("callable source budget exceeded");
  oresforge::source::validate_utf8(source);
  oresforge::source::reject_unlowered_topic_publish(source);
  return Parser(source,true).parse();
}
Module parse_index_root(std::string_view source) {
  if(source.size()>kMaxSource) throw std::runtime_error("callable source budget exceeded");
  oresforge::source::validate_utf8(source);
  oresforge::source::reject_unlowered_topic_publish(source);
  auto module=Parser(source).parse(true);
  verify(module);
  return module;
}
// Normal-flow SSA uses verified initializer identities, not declaration names.
Module parse_index_cfg_root(std::string_view source) {
  if(source.size()>kMaxSource) throw std::runtime_error("callable source budget exceeded");
  oresforge::source::validate_utf8(source);
  oresforge::source::reject_unlowered_topic_publish(source);
  auto module=Parser(source).parse(true,true);
  verify(module);
  return module;
}
void verify(const Module& m) {
  if(m.entry<0 || static_cast<std::size_t>(m.entry)>=m.functions.size())
    throw std::runtime_error("invalid callable main");
  if (m.functions.size()>kMaxFunctions)throw std::runtime_error("function count budget exceeded");
  std::map<std::string,std::size_t> names;
  std::size_t total=0;
  for (std::size_t fi=0;fi<m.functions.size();++fi) {
    const auto& fn=m.functions[fi];
    if(fn.name=="and" || fn.name=="or" || fn.name=="xor")
      throw std::runtime_error("reserved logical word as callable function name");
    for(const auto& parameter:fn.parameters)
      if(parameter=="and" || parameter=="or" || parameter=="xor")
        throw std::runtime_error("reserved logical word as callable parameter name");
    if(fn.name=="operator" || fn.name=="unsafe" || execution_domain_word(fn.name) || reserved_predicate_word(fn.name))
      throw std::runtime_error("reserved callable function name");
    for (const auto& p:fn.parameters)
      if (p=="operator" || p=="unsafe" || execution_domain_word(p) || reserved_predicate_word(p))
        throw std::runtime_error("reserved callable parameter name");
    if(fn.name.empty() || !names.emplace(fn.name,fi).second)
      throw std::runtime_error("duplicate or invalid function");
    if(fn.parameters.size()>(fi==static_cast<std::size_t>(m.entry)?kEntryArgs:kInternalArgs))throw std::runtime_error("function parameter budget exceeded");
    if(!fn.boolean_parameters.empty()&&fn.boolean_parameters.size()!=fn.parameters.size())
      throw std::runtime_error("invalid callable formal type inventory");
    if(fi==static_cast<std::size_t>(m.entry)&&std::any_of(fn.boolean_parameters.begin(),fn.boolean_parameters.end(),[](bool b){return b;}))
      throw std::runtime_error("Boolean entry parameter requires explicit int adapter");
    if(fn.nodes.empty() || fn.nodes.size()>kMaxMatcherNodesPerFunction)
      throw std::runtime_error("invalid callable function body");
    total+=fn.nodes.size();
    if(total>kMaxNodes)throw std::runtime_error("callable AST node budget exceeded");
    if(fn.result<0||static_cast<std::size_t>(fn.result)!=fn.nodes.size()-1)
      throw std::runtime_error("invalid callable return/root");
    const auto root_kind=fn.nodes[static_cast<std::size_t>(fn.result)].kind;
    const auto option_kind=[](Kind k) {
      return k==Kind::Some||k==Kind::None||k==Kind::OptionIf||k==Kind::OptionCall||k==Kind::OptionBindInt;
    };
    const auto result_kind=[](Kind k) {
      return k==Kind::Trap||k==Kind::ResultCall||k==Kind::Ok;
    };
    if(static_cast<int>(fn.returns_scalar_result)+static_cast<int>(fn.returns_scalar_option)+
       static_cast<int>(fn.returns_bool)+static_cast<int>(fn.returns_void)>1)
      throw std::runtime_error("conflicting scalar return types");
    if (fn.returns_scalar_result) {
      if(root_kind!=Kind::Trap && root_kind!=Kind::ResultCall && root_kind!=Kind::BindResult && root_kind!=Kind::Ok)
        throw std::runtime_error("invalid scalar Result return");
    } else if(fn.returns_scalar_option) {
      if(!option_kind(root_kind)) throw std::runtime_error("invalid scalar Option return");
    } else if(fn.returns_bool) {
      if(!boolean_kind(root_kind)) throw std::runtime_error("callable return type mismatch");
      if(fi==static_cast<std::size_t>(m.entry))
        throw std::runtime_error("Boolean entry requires explicit int adapter in this profile");
    } else if (root_kind==Kind::Trap || root_kind==Kind::BindResult || root_kind==Kind::ResultCall || root_kind==Kind::Ok || option_kind(root_kind) || boolean_kind(root_kind))
      throw std::runtime_error("callable int return cannot be Boolean or Result");
    // This stage-0 AST must be an owned tree, not an arbitrary dataflow DAG.
    // Otherwise a node on an untaken if-branch could be reused without ever
    // initializing its stack slot. Enforce one reachable parent per child.
    std::vector<unsigned> incoming(fn.nodes.size(),0);
    std::vector<int> parent(fn.nodes.size(),-1);
    for(std::size_t i=0;i<fn.nodes.size();++i) {
      const auto& n=fn.nodes[i];
      switch(n.kind) {
        case Kind::Constant: case Kind::Parameter: case Kind::BoolParameter: case Kind::Add:
        case Kind::Sub: case Kind::Mul: case Kind::Less: case Kind::LessEqual:
        case Kind::Greater: case Kind::GreaterEqual: case Kind::Equal:
        case Kind::NotEqual: case Kind::If: case Kind::BoolIf: case Kind::ConditionalReturn: case Kind::BoolConditionalReturn: case Kind::Call:
        case Kind::Boolean: case Kind::Not: case Kind::Ternary:
         case Kind::And: case Kind::Or: case Kind::BooleanXor: case Kind::Div: case Kind::Remainder: case Kind::Modulus: case Kind::Trap: case Kind::ResultCall: case Kind::BindResult: case Kind::Local: case Kind::Ok: case Kind::Some: case Kind::None: case Kind::OptionIf: case Kind::OptionCall: case Kind::BoolCall: case Kind::IntegerXor: case Kind::IntegerAnd: case Kind::ShiftLeft: case Kind::ShiftLogicalRight: case Kind::ShiftArithmeticRight: case Kind::OptionMatch: case Kind::OptionPayload: case Kind::ResultMatch: case Kind::ResultPayload: case Kind::BindInt: case Kind::OptionBindInt: case Kind::IntLocal: case Kind::AddChain: case Kind::AndChain: case Kind::BindSeq: break;
        default: throw std::runtime_error("unknown callable opcode");
      }
      if(n.kind!=Kind::Call && n.kind!=Kind::ResultCall && n.kind!=Kind::OptionCall && n.kind!=Kind::BoolCall && !n.name.empty())
        throw std::runtime_error("unexpected callable symbol payload");
      for(int arg:n.children) {
        if(arg<0 || static_cast<std::size_t>(arg)>=i)
          throw std::runtime_error("callable use before definition");
        parent[static_cast<std::size_t>(arg)]=static_cast<int>(i);
        if(++incoming[static_cast<std::size_t>(arg)]!=1)
          throw std::runtime_error("callable AST shared node");
      }
      std::size_t size=2;
      if(n.kind==Kind::Constant||n.kind==Kind::Boolean||n.kind==Kind::Parameter||n.kind==Kind::BoolParameter||n.kind==Kind::Local||n.kind==Kind::IntLocal||n.kind==Kind::None||n.kind==Kind::OptionPayload||n.kind==Kind::ResultPayload)size=0;
      else if(n.kind==Kind::Not||n.kind==Kind::Trap||n.kind==Kind::Some||n.kind==Kind::Ok)size=1;
      else if(n.kind==Kind::If||n.kind==Kind::BoolIf||n.kind==Kind::Ternary||n.kind==Kind::OptionIf||n.kind==Kind::OptionMatch||n.kind==Kind::ResultMatch)size=3;
      else if(n.kind==Kind::BindSeq) {
        if(n.children.size()<3||n.children.size()>kMaxChainOperands+1||n.value!=0)
          throw std::runtime_error("invalid compact binding sequence shape");
        size=n.children.size();
      }
      else if(n.kind==Kind::AddChain||n.kind==Kind::AndChain) {
        if(n.children.size()<3||n.children.size()>kMaxChainOperands||n.value!=0)
          throw std::runtime_error("invalid compact scalar chain shape");
        size=n.children.size();
      }
      else if(n.kind==Kind::ConditionalReturn||n.kind==Kind::BoolConditionalReturn) {
        if(n.children.size()<2||n.children.size()>66||n.value!=0)
          throw std::runtime_error("invalid conditional return shape");
        size=n.children.size();
      }
      else if(n.kind==Kind::Call||n.kind==Kind::ResultCall||n.kind==Kind::OptionCall||n.kind==Kind::BoolCall)size=n.children.size();
      if(n.children.size()!=size)throw std::runtime_error("callable operand arity mismatch");
      if(n.kind==Kind::Boolean && n.value!=0 && n.value!=1)
        throw std::runtime_error("invalid Boolean literal");
      const auto child_bool=[&](std::size_t pos) {
        return boolean_kind(fn.nodes.at(static_cast<std::size_t>(n.children.at(pos))).kind);
      };
      if(n.kind==Kind::ConditionalReturn||n.kind==Kind::BoolConditionalReturn) {
        const bool expected=n.kind==Kind::BoolConditionalReturn;
        if(expected!=fn.returns_bool||fn.returns_scalar_option||fn.returns_scalar_result)
          throw std::runtime_error("conditional return callable type mismatch");
        for(std::size_t j=0;j<2;++j) {
          const auto k=fn.nodes.at(static_cast<std::size_t>(n.children[j])).kind;
          if(child_bool(j)!=expected||option_kind(k)||result_kind(k)||k==Kind::BindResult)
            throw std::runtime_error("conditional return operand/fallback type mismatch");
        }
        std::vector<std::int64_t> seen;
        for(std::size_t j=2;j<n.children.size();++j) {
          const auto& selector=fn.nodes.at(static_cast<std::size_t>(n.children[j]));
          if(selector.kind!=(expected?Kind::Boolean:Kind::Constant)||
             std::find(seen.begin(),seen.end(),selector.value)!=seen.end())
            throw std::runtime_error("invalid conditional return selector");
          seen.push_back(selector.value);
        }
      }
      if(n.kind==Kind::Some||n.kind==Kind::Ok) {
        const auto k=fn.nodes.at(static_cast<std::size_t>(n.children[0])).kind;
        if(boolean_kind(k)||option_kind(k)||k==Kind::Trap||k==Kind::ResultCall||
           k==Kind::BindResult||k==Kind::Ok)
          throw std::runtime_error("constructor requires int payload");
      }
      if(n.kind==Kind::OptionMatch) {
        const auto subject_kind=fn.nodes.at(static_cast<std::size_t>(n.children[0])).kind;
        if(!option_kind(subject_kind)||child_bool(1)||child_bool(2))
          throw std::runtime_error("Option match requires Option subject and int arms");
        for(std::size_t j=1;j<3;++j) {
          const auto arm=fn.nodes.at(static_cast<std::size_t>(n.children[j])).kind;
          if(option_kind(arm)||arm==Kind::Trap||arm==Kind::ResultCall||
             arm==Kind::BindResult||arm==Kind::Ok)
            throw std::runtime_error("Option match requires int arms");
        }
      }
      if(n.kind==Kind::ResultMatch) {
        if(!result_kind(fn.nodes.at(static_cast<std::size_t>(n.children[0])).kind))
          throw std::runtime_error("Result match requires Result subject");
        for(std::size_t j=1;j<3;++j) {
          const auto arm=fn.nodes.at(static_cast<std::size_t>(n.children[j])).kind;
          if(child_bool(j)||option_kind(arm)||result_kind(arm)||arm==Kind::BindResult)
            throw std::runtime_error("Result match requires int arms");
        }
      }
      if(n.kind==Kind::OptionIf) {
        if(!child_bool(0)||!option_kind(fn.nodes.at(static_cast<std::size_t>(n.children[1])).kind)||
           !option_kind(fn.nodes.at(static_cast<std::size_t>(n.children[2])).kind))
          throw std::runtime_error("Option conditional requires bool and Option arms");
      }
      if(n.kind==Kind::Trap && child_bool(0))
        throw std::runtime_error("scalar trap must be an int or Result operand");
      if(n.kind==Kind::BindSeq) {
        if(fn.returns_bool||fn.returns_scalar_result||fn.returns_scalar_option)
          throw std::runtime_error("invalid compact binding sequence return type");
        for(std::size_t j=0;j<n.children.size();++j) {
          const auto k=fn.nodes.at(static_cast<std::size_t>(n.children[j])).kind;
          if(child_bool(j)||option_kind(k)||result_kind(k)||k==Kind::BindResult)
            throw std::runtime_error("invalid compact binding sequence operand type");
        }
      }
      if(n.kind==Kind::OptionBindInt) {
        const auto k=fn.nodes.at(static_cast<std::size_t>(n.children[0])).kind;
        if(!fn.returns_scalar_option || n.value!=0 || child_bool(0) ||
           option_kind(k) || result_kind(k) || k==Kind::BindResult ||
           !option_kind(fn.nodes.at(static_cast<std::size_t>(n.children[1])).kind))
          throw std::runtime_error("invalid Option int binding");
      }
      if(n.kind==Kind::BindInt) {
        // value 1 marks a statement call: child 0 is a call whose result no
        // later node may read.
        const bool discards=n.value==1;
        const auto first=fn.nodes.at(static_cast<std::size_t>(n.children[0])).kind;
        if(discards && first!=Kind::Call && first!=Kind::BoolCall)
          throw std::runtime_error("statement call requires a call");
        if(fn.returns_bool || fn.returns_scalar_result || fn.returns_scalar_option ||
           (n.value!=0 && !discards) || (child_bool(0) && !discards) || child_bool(1) ||
           option_kind(fn.nodes.at(static_cast<std::size_t>(n.children[0])).kind) ||
           option_kind(fn.nodes.at(static_cast<std::size_t>(n.children[1])).kind) ||
           result_kind(fn.nodes.at(static_cast<std::size_t>(n.children[0])).kind) ||
           result_kind(fn.nodes.at(static_cast<std::size_t>(n.children[1])).kind) ||
           fn.nodes.at(static_cast<std::size_t>(n.children[0])).kind==Kind::BindResult ||
           fn.nodes.at(static_cast<std::size_t>(n.children[1])).kind==Kind::BindResult)
          throw std::runtime_error("invalid immutable scalar int binding");
      }
      if(n.kind==Kind::BindResult) {
        if(!fn.returns_scalar_result || i!=static_cast<std::size_t>(fn.result) ||
           fn.nodes.at(static_cast<std::size_t>(n.children[0])).kind!=Kind::ResultCall ||
           (fn.nodes.at(static_cast<std::size_t>(n.children[1])).kind!=Kind::Trap &&
            fn.nodes.at(static_cast<std::size_t>(n.children[1])).kind!=Kind::ResultCall &&
            fn.nodes.at(static_cast<std::size_t>(n.children[1])).kind!=Kind::Ok))
          throw std::runtime_error("invalid scalar Result binding");
      }
      if(n.kind==Kind::Not && !child_bool(0))
        throw std::runtime_error("condition_not_bool: negation requires bool");
      if(n.kind==Kind::If||n.kind==Kind::BoolIf||n.kind==Kind::Ternary) {
        if(!child_bool(0)) throw std::runtime_error("condition_not_bool: conditional requires bool");
        if(n.kind==Kind::BoolIf) {
          if(!child_bool(1)||!child_bool(2)) throw std::runtime_error("Boolean conditional requires bool arms");
        } else if(child_bool(1)||child_bool(2)) throw std::runtime_error("conditional branch is not int");
      } else if(n.kind==Kind::AddChain||n.kind==Kind::AndChain) {
        const bool want_bool=n.kind==Kind::AndChain;
        for(std::size_t j=0;j<n.children.size();++j) {
          const auto k=fn.nodes.at(static_cast<std::size_t>(n.children[j])).kind;
          if(child_bool(j)!=want_bool||option_kind(k)||result_kind(k)||k==Kind::BindResult)
            throw std::runtime_error("invalid compact scalar chain operand type");
        }
      } else if(n.kind==Kind::And||n.kind==Kind::Or) {
        if(!child_bool(0)||!child_bool(1))
          throw std::runtime_error("condition_not_bool: logical operands require bool");
      } else if(n.kind==Kind::BooleanXor) {
        if(!child_bool(0)||!child_bool(1))
          throw std::runtime_error("Boolean Xor requires two bool operands");
        if(std::any_of(m.functions.begin(),m.functions.end(),
                       [](const Function& f){return f.name=="Xor";}) ||
           std::find(fn.parameters.begin(),fn.parameters.end(),"Xor")!=fn.parameters.end())
          throw std::runtime_error("Boolean Xor intrinsic is shadowed by a source declaration");
      } else if(n.kind==Kind::Equal||n.kind==Kind::NotEqual) {
        if(child_bool(0)!=child_bool(1)) throw std::runtime_error("comparison operand type mismatch");
      } else if(n.kind==Kind::Remainder||n.kind==Kind::Modulus||n.kind==Kind::Div) {
        if(n.value!=0 || child_bool(0)||child_bool(1) ||
           option_kind(fn.nodes.at(static_cast<std::size_t>(n.children[0])).kind) ||
           option_kind(fn.nodes.at(static_cast<std::size_t>(n.children[1])).kind) ||
           result_kind(fn.nodes.at(static_cast<std::size_t>(n.children[0])).kind) ||
           result_kind(fn.nodes.at(static_cast<std::size_t>(n.children[1])).kind) ||
           fn.nodes.at(static_cast<std::size_t>(n.children[0])).kind==Kind::BindResult ||
           fn.nodes.at(static_cast<std::size_t>(n.children[1])).kind==Kind::BindResult)
          throw std::runtime_error(n.kind==Kind::Div?"Integer.div_trunc requires two int operands":n.kind==Kind::Modulus?"Integer.mod requires two int operands":"Integer.rem requires two int operands");
        if(std::any_of(m.functions.begin(),m.functions.end(),
                       [](const Function& f){return f.name=="Integer";}) ||
           std::find(fn.parameters.begin(),fn.parameters.end(),"Integer")!=fn.parameters.end())
          throw std::runtime_error("Integer intrinsic is shadowed");
      } else if(n.kind==Kind::ShiftLeft||n.kind==Kind::ShiftLogicalRight||n.kind==Kind::ShiftArithmeticRight) {
        if(n.value!=0 || child_bool(0)||child_bool(1))
          throw std::runtime_error("shift requires two int operands");
        for(auto child:n.children) {
          const auto kind=fn.nodes.at(static_cast<std::size_t>(child)).kind;
          if(option_kind(kind)||result_kind(kind)||kind==Kind::BindResult)
            throw std::runtime_error("shift requires scalar integer operands");
        }
      } else if(n.kind==Kind::IntegerXor||n.kind==Kind::IntegerAnd||n.kind==Kind::Add||n.kind==Kind::Sub||n.kind==Kind::Mul||
                n.kind==Kind::Less||n.kind==Kind::LessEqual||n.kind==Kind::Greater||
                n.kind==Kind::GreaterEqual) {
        if(child_bool(0)||child_bool(1)) throw std::runtime_error("Boolean is not an int");
      }
      if(n.kind==Kind::Parameter||n.kind==Kind::BoolParameter) {
        if(n.value<0||static_cast<std::uint64_t>(n.value)>=fn.parameters.size())
          throw std::runtime_error("invalid callable parameter");
        if(bool_formal(fn,static_cast<std::size_t>(n.value))!=(n.kind==Kind::BoolParameter))
          throw std::runtime_error("callable parameter type mismatch");
      }
      if(n.kind==Kind::Call||n.kind==Kind::ResultCall||n.kind==Kind::OptionCall||n.kind==Kind::BoolCall) {
        if(n.callee<0 || static_cast<std::size_t>(n.callee)>=m.functions.size())
          throw std::runtime_error("invalid callable target");
        const auto& target=m.functions[static_cast<std::size_t>(n.callee)];
        if(target.returns_scalar_result && n.callee==m.entry)
          throw std::runtime_error("calls to scalar Result entry are unsupported");
        if(target.returns_scalar_result!=(n.kind==Kind::ResultCall))
          throw std::runtime_error("scalar Result call type mismatch");
        if(target.returns_scalar_option!=(n.kind==Kind::OptionCall))
          throw std::runtime_error("scalar Option call type mismatch");
        if(target.returns_bool!=(n.kind==Kind::BoolCall))
          throw std::runtime_error("callable Boolean target type mismatch; declare bool helpers before use");
        if(n.kind==Kind::OptionCall && n.callee==m.entry)
          throw std::runtime_error("calls to scalar Option entry are unsupported");
        if(actual_count(n)!=target.parameters.size())
          throw std::runtime_error("function arity mismatch");
        if(n.name!=target.name)throw std::runtime_error("callable target/name mismatch");
        if(n.formal_sources!=bind_call_slots(n,target))throw std::runtime_error("invalid callable slot permutation");
        if(!target.boolean_parameters.empty()&&target.boolean_parameters.size()!=target.parameters.size())
          throw std::runtime_error("invalid callable formal type inventory");
        for(std::size_t j=0;j<target.parameters.size();++j) {
          const auto source=source_for_formal(n,j);
          const bool actual=source<n.children.size()?child_bool(source):false;
          if(actual!=bool_formal(target,j))throw std::runtime_error(actual?"Boolean is not an int argument":"int is not a Boolean argument");
        }
        if(!n.actual_labels.empty() && std::find(fn.parameters.begin(),fn.parameters.end(),n.name)!=fn.parameters.end())
          throw std::runtime_error("named callable target shadowed by parameter");
      } else if(n.callee!=-1||!n.actual_labels.empty()||!n.formal_sources.empty()||!n.trailing_immediates.empty())
        throw std::runtime_error("unexpected callable target or slot metadata");
    }
    if(fn.returns_void) {
      if(fi==static_cast<std::size_t>(m.entry)) throw std::runtime_error("void entry is unsupported");
      // Every path ends in the literal 0: a void function has no value to leak.
      // The loop above already proved the nodes form an owned tree.
      std::vector<int> ends{fn.result};
      while(!ends.empty()) {
        const auto at=ends.back();
        ends.pop_back();
        const auto& end=fn.nodes[static_cast<std::size_t>(at)];
        if(end.kind==Kind::If) { ends.push_back(end.children[1]); ends.push_back(end.children[2]); }
        else if(end.kind==Kind::BindInt) ends.push_back(end.children[1]);
        else if(end.kind==Kind::BindSeq) ends.push_back(end.children.back());
        else if(end.kind!=Kind::Constant||end.value!=0)
          throw std::runtime_error("void callable returns a value");
      }
    }
    for(std::size_t i=0;i<fn.nodes.size();++i) {
      const unsigned expected=(i==static_cast<std::size_t>(fn.result))?0u:1u;
      if(incoming[i]!=expected)
        throw std::runtime_error("callable AST unreachable node");
      const auto& n=fn.nodes[i];
      const auto parent_id=parent[i];
      const auto* p=parent_id<0?nullptr:&fn.nodes[static_cast<std::size_t>(parent_id)];
      if(n.kind==Kind::Call && m.functions[static_cast<std::size_t>(n.callee)].returns_void &&
         !(p && p->kind==Kind::BindInt && p->value==1 && p->children[0]==static_cast<int>(i)))
        throw std::runtime_error("void call has no value");
      if(option_kind(n.kind)) {
        const bool permitted=p ? ((p->kind==Kind::OptionIf && p->children[0]!=static_cast<int>(i)) ||
                                  (p->kind==Kind::OptionMatch && p->children[0]==static_cast<int>(i)) ||
                                  (p->kind==Kind::OptionBindInt && p->children[1]==static_cast<int>(i)))
                               : fn.returns_scalar_option;
        if(!permitted)throw std::runtime_error("scalar Option value requires typed terminal return or match subject");
      }
      if(n.kind==Kind::OptionPayload||n.kind==Kind::ResultPayload) {
        const bool result=n.kind==Kind::ResultPayload;
        if(n.value<0 || static_cast<std::uint64_t>(n.value)>=i ||
           !(result?result_kind(fn.nodes[static_cast<std::size_t>(n.value)].kind):
                    option_kind(fn.nodes[static_cast<std::size_t>(n.value)].kind)))
          throw std::runtime_error(result?"invalid Result payload subject":"invalid Option payload subject");
        bool dominated=false;
        int current=static_cast<int>(i);
        for(int owner_id=parent[i];owner_id>=0;owner_id=parent[static_cast<std::size_t>(owner_id)]) {
          const auto& owner=fn.nodes[static_cast<std::size_t>(owner_id)];
          if(owner.kind==(result?Kind::ResultMatch:Kind::OptionMatch) && owner.children[0]==n.value &&
             owner.children[1]==current) {dominated=true;break;}
          current=owner_id;
        }
        if(!dominated)throw std::runtime_error(result?"Result payload outside Ok arm":"Option payload outside Some arm");
      }
      if(result_kind(n.kind)) {
        const bool match_subject=p&&p->kind==Kind::ResultMatch&&p->children[0]==static_cast<int>(i);
        const bool terminal=!p&&fn.returns_scalar_result;
        const bool bound_terminal=p&&p->kind==Kind::BindResult&&p->children[1]==static_cast<int>(i);
        const bool call_operand=p&&((n.kind==Kind::ResultCall&&
            (p->kind==Kind::Trap||p->kind==Kind::BindResult))||
            (n.kind==Kind::Ok&&p->kind==Kind::Trap));
        if(!(match_subject||terminal||bound_terminal||call_operand)) {
          if(n.kind==Kind::Ok)throw std::runtime_error("Ok requires terminal Result return");
          if(n.kind==Kind::Trap)throw std::runtime_error("scalar trap must be a terminal Result boundary");
          throw std::runtime_error("scalar Result value requires return or postfix propagation");
        }
      }
      if(n.kind==Kind::IntLocal) {
        if(n.value<0 || static_cast<std::uint64_t>(n.value)>=i)
          throw std::runtime_error("invalid immutable int local source");
        bool dominated=false;
        int current=static_cast<int>(i);
        for(int owner_id=parent[i];owner_id>=0;owner_id=parent[static_cast<std::size_t>(owner_id)]) {
          const auto& owner=fn.nodes[static_cast<std::size_t>(owner_id)];
          if((owner.kind==Kind::BindInt || owner.kind==Kind::OptionBindInt) && owner.value==0 && owner.children[0]==n.value && owner.children[1]==current) {
            dominated=true;
            break;
          }
          if(owner.kind==Kind::BindSeq) {
            const auto init=std::find(owner.children.begin(),owner.children.end(),static_cast<int>(n.value));
            const auto use=std::find(owner.children.begin(),owner.children.end(),current);
            if(init!=owner.children.end() && use!=owner.children.end() && init<use) {
              dominated=true;
              break;
            }
          }
          current=owner_id;
        }
        if(!dominated)throw std::runtime_error("immutable int local outside binding continuation");
      }
      if(n.kind==Kind::Local) {
        const auto& root=fn.nodes[static_cast<std::size_t>(fn.result)];
        if(root.kind!=Kind::BindResult || n.value!=root.children[0] ||
           n.value<0 || static_cast<std::size_t>(n.value)>=i)
          throw std::runtime_error("invalid scalar Result local use");
        int current=static_cast<int>(i);
        while(parent[static_cast<std::size_t>(current)]>=0 &&
              parent[static_cast<std::size_t>(current)]!=fn.result)
          current=parent[static_cast<std::size_t>(current)];
        if(current!=root.children[1])
          throw std::runtime_error("invalid scalar Result local use");
      }
    }
  }
  if(m.functions[static_cast<std::size_t>(m.entry)].name!="main")
    throw std::runtime_error("callable entry is not main");
}
std::int64_t interpret(const Module& m,std::span<const std::int64_t> args) {
  verify(m);
  if(m.functions.at(static_cast<std::size_t>(m.entry)).returns_scalar_result)
    throw std::runtime_error("scalar Result requires run-result-calls");
  if(m.functions.at(static_cast<std::size_t>(m.entry)).returns_scalar_option)
    throw std::runtime_error("scalar Option requires run-option-calls");
  Evaluator eval{m};
  return eval.evaluate(static_cast<std::size_t>(m.entry),args,0);
}
ArithmeticResult interpret_result(const Module& m,std::span<const std::int64_t> args) {
  verify(m);
  if(!m.functions.at(static_cast<std::size_t>(m.entry)).returns_scalar_result)
    throw std::runtime_error("run-result-calls requires Result<int,Error> entry");
  Evaluator eval{m};
  return eval.evaluate_result(static_cast<std::size_t>(m.entry),args,0);
}
ScalarOption interpret_option(const Module& m,std::span<const std::int64_t> args) {
  verify(m);
  if(!m.functions.at(static_cast<std::size_t>(m.entry)).returns_scalar_option)
    throw std::runtime_error("run-option-calls requires Option<int> entry");
  Evaluator eval{m};
  return eval.evaluate_option(static_cast<std::size_t>(m.entry),args,0);
}
ScalarOutcome interpret_effect(const Module& m,std::span<const std::int64_t> args) {
  verify(m);
  Evaluator eval{m};
  const auto entry=static_cast<std::size_t>(m.entry);
  try {
    const auto& fn=m.functions.at(entry);
    if(fn.returns_scalar_result) {
      const auto r=eval.evaluate_result(entry,args,0);
      return {r.value,static_cast<std::uint64_t>(r.status),ArithmeticStatus::Ok};
    }
    if(fn.returns_scalar_option) {
      const auto r=eval.evaluate_option(entry,args,0);
      return {r.value,r.tag,ArithmeticStatus::Ok};
    }
    return {eval.evaluate(entry,args,0),0,ArithmeticStatus::Ok};
  } catch(const ArithmeticFailure& failure) {
    return {0,0,failure.status};
  }
}
std::size_t elide_identity_wrappers(Module& m) {
  verify(m);
  std::vector<std::vector<std::size_t>> edges(m.functions.size());
  for(std::size_t i=0;i<m.functions.size();++i) {
    const auto& f=m.functions[i];
    if(f.returns_bool||f.returns_void||f.returns_scalar_result||f.returns_scalar_option||
       std::any_of(f.boolean_parameters.begin(),f.boolean_parameters.end(),[](bool b){return b;})||
       !f.index_local_names.empty()||!f.index_local_kinds.empty())
      throw std::runtime_error("E_WRAPPER_PROFILE");
    // Narrow scalar expression trees only. Exclude local initialization,
    // conditional handlers, variants, and special execution paths.
    for(const auto& n:f.nodes) {
      switch(n.kind) {
        case Kind::Constant:case Kind::Parameter:case Kind::Add:
        case Kind::Sub:case Kind::Mul: break;
        case Kind::Call:
          if(n.callee==m.entry||!n.trailing_immediates.empty())
            throw std::runtime_error("E_WRAPPER_PROFILE");
          edges[i].push_back(static_cast<std::size_t>(n.callee));
          break;
        default:throw std::runtime_error("E_WRAPPER_PROFILE");
      }
    }
  }
  // The native emitter has an observable depth trap at 128. In this
  // verified <=64-vertex closed DAG neither original nor rewrite hits it.
  if(!wrapper_graph_v1::admitted(edges))throw std::runtime_error("E_WRAPPER_PROFILE");
  std::vector<int> targets(m.functions.size(),-1);
  for(std::size_t i=0;i<m.functions.size();++i) {
    const auto& f=m.functions[i];
    const auto& n=f.nodes.at(static_cast<std::size_t>(f.result));
    if(static_cast<int>(i)==m.entry||f.source_public||n.kind!=Kind::Call||
       !n.actual_labels.empty()||!n.formal_sources.empty()||
       n.children.size()!=f.parameters.size()||
       !edges.at(static_cast<std::size_t>(n.callee)).empty())continue;
    bool identity=true;
    for(std::size_t j=0;j<n.children.size();++j) {
      const auto& a=f.nodes.at(static_cast<std::size_t>(n.children[j]));
      identity &= a.kind==Kind::Parameter && a.value==static_cast<std::int64_t>(j);
    }
    if(identity)targets[i]=n.callee;
  }
  // Work on a copy; failed post-validation cannot publish a partial rewrite.
  Module next=m;
  std::size_t count=0;
  for(auto& f:next.functions)for(auto& n:f.nodes) {
    if(n.kind!=Kind::Call||!n.actual_labels.empty()||!n.formal_sources.empty())continue;
    const int target=targets.at(static_cast<std::size_t>(n.callee));
    if(target>=0){n.callee=target;n.name=next.functions.at(static_cast<std::size_t>(target)).name;++count;}
  }
  verify(next);
  m=std::move(next);
  return count;
}
std::string emit_asm(const Module& m,Arch arch) {
  if(arch!=Arch::X86_64)
    throw std::runtime_error("native callable backend currently supports x86_64 only");
  verify(m);
  return Native{m}.build();
}
void verify_direct(const Module& m,std::size_t arity) {
  const auto valid=[](std::string_view name) {
    const auto alpha=[](char c){return c=='_'||(c>='a'&&c<='z')||(c>='A'&&c<='Z');};
    if(name.empty()||!alpha(name.front()))return false;
    for(char c:name)if(!alpha(c)&&!digit(c))return false;
    for(auto word:{"bool","init","fnc","define","pub","int","return","if","then","else",
                   "http","serial","true","false"})if(name==word)return false;
    return true;
  };
  if(arity>kEntryArgs||m.functions.size()>kMaxFunctions)
    throw std::runtime_error("direct profile budget exceeded");
  for(const auto& fn:m.functions){
    if(fn.parameters.size()>kEntryArgs||fn.nodes.size()>kMaxNodesPerFunction)
      throw std::runtime_error("direct function budget exceeded");
    if(!valid(fn.name))throw std::runtime_error("duplicate or invalid function");
    std::set<std::string> params;
    for(const auto& p:fn.parameters)if(!valid(p)||!params.insert(p).second)
      throw std::runtime_error("invalid or duplicate callable parameter");
    if(fn.returns_bool||fn.returns_void||fn.returns_scalar_result||fn.returns_scalar_option||
       std::any_of(fn.boolean_parameters.begin(),fn.boolean_parameters.end(),[](bool b){return b;}))
      throw std::runtime_error("direct profile requires integer functions");
    for(const auto& n:fn.nodes){
      switch(n.kind){
        case Kind::Constant:case Kind::Parameter:break;
        case Kind::Add:case Kind::Sub:case Kind::Mul:case Kind::Less:case Kind::LessEqual:
        case Kind::Greater:case Kind::GreaterEqual:case Kind::Equal:case Kind::NotEqual:
        case Kind::If:case Kind::Call:
          if(n.value!=0)throw std::runtime_error("unexpected callable numeric payload");
          break;
        default:throw std::runtime_error("unsupported direct profile node");
      }
      if(!n.trailing_immediates.empty()||!n.actual_labels.empty()||!n.formal_sources.empty())
        throw std::runtime_error("direct profile requires positional calls");
    }
  }
  verify(m);
  if(m.functions.at(static_cast<std::size_t>(m.entry)).parameters.size()!=arity)
    throw std::runtime_error(arity?"callable entry arity mismatch":"callable entry must have zero parameters");
}
Module parse_direct(std::string_view source,std::size_t arity) {
  auto m=parse(source);
  verify_direct(m,arity);
  return m;
}
std::string emit_direct_asm(const Module& m,Arch arch,std::size_t arity) {
  if(arch!=Arch::X86_64)throw std::runtime_error("direct profile requires x86_64");
  verify_direct(m,arity);
  Native native{m};
  native.direct_fuel=true;
  const std::string entry=arity?"oresforge_entry_i64_"+std::to_string(arity):"oresforge_entry";
  // Save the host's callee-saved register and align the stack. Private
  // functions share the counter. r8 tracks depth and r9 carries errors.
  native.out<<".text\n.globl "<<entry<<"\n.type "<<entry<<", @function\n"<<entry
            <<":\n  pushq %r12\n  movq $"<<kMaxEvalSteps<<", %r12\n  xorl %r8d, %r8d\n"
            <<"  call "<<native.symbol(static_cast<std::size_t>(m.entry))
            <<"\n  popq %r12\n  testq %r9, %r9\n  jne .Lores_legacy_fault\n  ret\n"
            <<".size "<<entry<<", .-"<<entry<<"\n.Lores_budget:\n  ud2\n";
  for(std::size_t i=0;i<m.functions.size();++i)native.emit_function(i);
  native.emit_tail();
  return native.out.str();
}
static std::string qualified_provider_name(std::string_view package,
    std::string_view version,std::string_view ns,std::string_view decl,Arch arch,bool portable=false) {
  auto alpha=[](char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z');};
  auto ident=[&](std::string_view s){
    if(s.empty()||s.size()>128||!(alpha(s.front())||s.front()=='_'))return false;
    return std::all_of(s.begin(),s.end(),[&](char c){return alpha(c)||digit(c)||c=='_';});
  };
  if(arch!=Arch::X86_64||!ident(package)||!ident(ns)||!ident(decl)||decl=="main"||
      version.empty()||version.size()>64||!std::all_of(version.begin(),version.end(),[&](char c){
        return alpha(c)||digit(c)||c=='.'||c=='-'||c=='+';
      }))throw std::runtime_error("E_QUALIFIED_PROVIDER: identity or target");
  std::string name="atto_pkg_v1";
  constexpr std::string_view hex="0123456789abcdef";
  for(auto field:{package,version,ns,decl}){
    name.push_back('_');
    for(char raw:field){const auto byte=static_cast<unsigned char>(raw);name.push_back(hex[byte>>4]);name.push_back(hex[byte&15]);}
  }
  // Forge ScalarOutcome has a different calling convention from the
  // Cranelift status/out and LLVM direct i64 ABIs. Never alias their names.
  name+=portable?"_portable_i64a0":"_forge_outcome0";
  return name;
}
static std::string emit_provider_impl(std::string_view source, std::string_view package,
    std::string_view version,std::string_view ns,std::string_view decl,Arch arch,bool portable) {
  const auto name=qualified_provider_name(package,version,ns,decl,arch,portable);
  if(source.size()>4096||source.find('\0')!=std::string_view::npos)
    throw std::runtime_error("E_QUALIFIED_PROVIDER: source budget");
  const std::string header="namespace "+std::string(ns)+";\npub fnc "+std::string(decl)+"(): int { return ";
  constexpr std::string_view tail="; }\n";
  if(!source.starts_with(header)||!source.ends_with(tail)||source.size()<header.size()+tail.size())
    throw std::runtime_error("E_QUALIFIED_PROVIDER: exact public zero-argument provider required");
  const auto expr=source.substr(header.size(),source.size()-header.size()-tail.size());
  if(expr.empty()||expr.size()>1024||!std::all_of(expr.begin(),expr.end(),[](char c){
        return digit(c)||std::string_view(" +-*/()").find(c)!=std::string_view::npos;
      })||expr.find("//")!=std::string_view::npos||expr.find("/*")!=std::string_view::npos||
      expr.find("*/")!=std::string_view::npos)
    throw std::runtime_error("E_QUALIFIED_PROVIDER: closed integer expression required");
  const auto m=parse("pub fnc main(): int { return "+std::string(expr)+"; }");
  verify(m);
  const auto& entry=m.functions.at(static_cast<std::size_t>(m.entry));
  if(m.functions.size()!=1||!entry.parameters.empty()||entry.returns_bool||
     entry.returns_scalar_option||entry.returns_scalar_result)
    throw std::runtime_error("E_QUALIFIED_PROVIDER: unexpected typed entry");
  return portable?Native{m}.build_portable(name):Native{m}.build_qualified(name);
}
std::string emit_qualified_provider_asm(std::string_view source,std::string_view package,
    std::string_view version,std::string_view ns,std::string_view decl,Arch arch) {
  return emit_provider_impl(source,package,version,ns,decl,arch,false);
}
std::string emit_portable_provider_asm(std::string_view source,std::string_view package,
    std::string_view version,std::string_view ns,std::string_view decl,Arch arch) {
  return emit_provider_impl(source,package,version,ns,decl,arch,true);
}

static std::string emit_consumer_impl(std::string_view source,std::span<const std::string> bindings,Arch arch,bool portable) {
  auto deny=[](const char* s){throw std::runtime_error(std::string("E_QUALIFIED_CONSUMER: ")+s);};
  if(arch!=Arch::X86_64||source.size()>4096||bindings.empty()||bindings.size()>8)deny("budget or target");
  constexpr std::string_view prefix="pub fnc main(): int { return ",suffix="; }\n";
  if(!source.starts_with(prefix)||!source.ends_with(suffix)||source.size()<prefix.size()+suffix.size())deny("closed main");
  const auto expr=source.substr(prefix.size(),source.size()-prefix.size()-suffix.size());
  auto alpha=[](char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z');};
  if(expr.empty()||expr.size()>1024||!std::all_of(expr.begin(),expr.end(),[&](char c){
      return alpha(c)||digit(c)||std::string_view("_ +-*/()").find(c)!=std::string_view::npos;
    })||expr.find("//")!=std::string_view::npos||expr.find("/*")!=std::string_view::npos||
    expr.find("*/")!=std::string_view::npos)deny("closed expression");
  std::map<std::string,std::string> imports;
  std::set<std::string> identities;
  for(const auto& binding:bindings){
    if(binding.size()>600)deny("binding budget");
    std::vector<std::string_view> parts;
    std::string_view rest=binding;
    for(;;){auto pos=rest.find(':');parts.push_back(rest.substr(0,pos));if(pos==std::string_view::npos)break;rest.remove_prefix(pos+1);}
    if(parts.size()!=5)deny("binding fields");
    const auto alias=parts[0];
    if(!alias.starts_with("pkg_")||alias.size()<=4||alias.size()>128||!std::all_of(alias.begin(),alias.end(),[&](char c){
        return alpha(c)||digit(c)||c=='_';
      }))deny("alias");
    const auto name=qualified_provider_name(parts[1],parts[2],parts[3],parts[4],arch,portable);
    if(!identities.insert(name).second||!imports.emplace(std::string(alias),name).second)deny("duplicate binding");
  }
  // Synthetic checker declarations only. The emitter replaces every such
  // definition with a local adapter calling the actual undefined export.
  std::string unit(source);
  for(const auto& [alias,name]:imports)unit+="pub fnc "+alias+"(): int { return 0; }\n";
  const auto m=parse(unit);verify(m);
  if(m.functions.size()!=imports.size()+1)deny("declaration inventory");
  const auto& entry=m.functions.at(static_cast<std::size_t>(m.entry));
  if(entry.name!="main"||!entry.parameters.empty()||entry.returns_bool||entry.returns_scalar_option||entry.returns_scalar_result)deny("entry ABI");
  std::set<std::string> used;
  for(const auto& n:entry.nodes){
    switch(n.kind){
      case Kind::Constant:case Kind::Add:case Kind::Sub:case Kind::Mul:case Kind::Div:break;
      case Kind::Call:{
        if(!n.children.empty()||!n.trailing_immediates.empty()||!n.actual_labels.empty()||n.callee<0)deny("call shape");
        const auto& name=m.functions.at(static_cast<std::size_t>(n.callee)).name;
        if(!imports.contains(name))deny("unbound call");
        used.insert(name);break;
      }
      default:deny("unsupported typed expression");
    }
  }
  if(used.size()!=imports.size())deny("unused binding");
  for(const auto& f:m.functions)if(f.name!="main"){
    if(!imports.contains(f.name)||!f.parameters.empty()||f.returns_bool||f.returns_void||f.returns_scalar_option||f.returns_scalar_result)deny("signature");
  }
  return Native{m}.build_qualified_consumer(imports,portable);
}
std::string emit_qualified_consumer_asm(std::string_view source,std::span<const std::string> bindings,Arch arch) {
  return emit_consumer_impl(source,bindings,arch,false);
}
std::string emit_portable_consumer_asm(std::string_view source,std::span<const std::string> bindings,Arch arch) {
  return emit_consumer_impl(source,bindings,arch,true);
}

std::string emit_stack_guarded_asm(const Module& m,Arch arch) {
  if(arch!=Arch::X86_64)
    throw std::runtime_error("E_FORGE_STACK_PROFILE: x86_64 only");
  verify(m);
  const auto& entry=m.functions.at(static_cast<std::size_t>(m.entry));
  if(!entry.parameters.empty() || entry.returns_bool || entry.returns_scalar_option || entry.returns_scalar_result)
    throw std::runtime_error("E_FORGE_STACK_PROFILE: requires main(): int");
  // The estimator rejects graph shapes outside its verified scalar envelope.
  const auto required=native_stack_envelope(m);
  return Native{m}.build_stack_guarded(required);
}

// Separate assembly generated only at compiler-owned function boundaries.
// Local branch/return labels restart per object; cross-function names are
// exact byte encodings, never numeric declaration slots or textual rewrites.
std::vector<std::string> plan_linked_partitions(std::string_view source) {
  if(source.size()>65536)throw std::runtime_error("E_FORGE_OBJECT: source budget");
  // Namespace metadata is not retained by this parser: reject it rather
  // than advertise package-qualified identity. All scalar bodies checked.
  auto m=parse_index_root(source);
  std::vector<std::size_t> order;
  for(std::size_t i=0;i<m.functions.size();++i){
    if(m.functions[i].name.size()>128)throw std::runtime_error("E_FORGE_OBJECT: name budget");
    order.push_back(i);
  }
  std::sort(order.begin(),order.end(),[&](auto a,auto b){return m.functions[a].name<m.functions[b].name;});
  std::vector<std::string> parts;
  for(auto i:order){
    Native n{m,true};n.out<<".text\n";n.emit_function(i);n.emit_tail();
    parts.push_back(n.out.str());
  }
  Native entry{m,true};entry.emit_entry();entry.emit_tail();parts.push_back(entry.out.str());
  return parts;
}
ObjectGeneration LinkedObjectSession::build(std::string_view source,bool cold) {
  return build_impl(source,cold,{});
}
ObjectGeneration LinkedObjectSession::build_checked(std::string_view source,const Validator& validate,bool cold) {
  if(!validate)throw std::invalid_argument("generation validator required");
  return build_impl(source,cold,validate);
}
ObjectGeneration LinkedObjectSession::build_impl(std::string_view source,bool cold,const Validator& validate) {
  if(building_)throw std::runtime_error("E_FORGE_OBJECT: reentrant build");
  building_=true;
  struct Reset {bool& active;~Reset(){active=false;}} reset{building_};
  if(observation_)observation_->prepare();
  const auto parts=plan_linked_partitions(source);
  std::map<std::string,std::vector<std::uint8_t>> next;
  ObjectGeneration result{};
  std::size_t total=0;
  bool retain=true;
  for(const auto& part:parts){
    auto hit=prior_.find(part);
    std::vector<std::uint8_t> bytes;
    if(!cold&&hit!=prior_.end()){bytes=hit->second;++result.reused;}
    else{bytes=assemble_(part);++result.compiled;}
    if(bytes.empty()||bytes.size()>1024u*1024u)throw std::runtime_error("E_FORGE_OBJECT: object budget");
    total+=part.size()+bytes.size();
    if(total>8u*1024u*1024u){retain=false;next.clear();}
    if(retain)next.emplace(part,bytes);
    result.objects.push_back(std::move(bytes));
  }
  result.retained=retain;
  // Validate before publication or eviction, including over-budget candidates.
  // The ordinary build remains object-only; no untrusted object loader.
  if(validate)validate(result);
  if(result.retained)prior_=std::move(next);else prior_.clear();
  if(observation_)observation_->commit(result);
  return result;
}

std::string emit_actor_conditional_asm(const Module& m,Arch arch) {
  if(arch!=Arch::X86_64) throw std::runtime_error("actor conditional requires x86_64");
  verify(m);
  if(m.functions.size()!=1) throw std::runtime_error("actor conditional requires one scalar function");
  const auto& fn=m.functions.at(static_cast<std::size_t>(m.entry));
  if(fn.returns_bool||fn.returns_scalar_result||fn.returns_scalar_option)
    throw std::runtime_error("actor conditional requires int return");
  // Fail closed for every node, including dead branches. The verified tree
  // has a single parent per node and no forward references or shared slots.
  for(const auto& n:fn.nodes) {
    switch(n.kind) {
      case Kind::Constant:case Kind::Parameter:case Kind::Boolean:
      case Kind::Add:case Kind::Sub:case Kind::Mul:case Kind::Less:
      case Kind::LessEqual:case Kind::Greater:case Kind::GreaterEqual:
      case Kind::Equal:case Kind::NotEqual:case Kind::If:case Kind::Ternary:
      case Kind::BoolIf:case Kind::Not:case Kind::And:case Kind::Or:
      case Kind::BooleanXor:case Kind::IntegerXor:case Kind::IntegerAnd:break;
      default:throw std::runtime_error("actor conditional unsupported opcode");
    }
  }
  std::ostringstream out;
  const auto bytes=((48+fn.nodes.size()*8+15)/16)*16+8;
  auto slot=[](int i){return std::to_string(48+static_cast<std::size_t>(i)*8)+"(%rsp)";};
  auto admit=[&] {
    out<<"  movq 40(%rsp), %rdi\n  movl $1, %esi\n"
       <<"  call oresforge_actor_admit_work@PLT\n  testl %eax, %eax\n  jnz .Lac_denied\n";
  };
  out<<".text\n.globl oresforge_actor_conditional\n.type oresforge_actor_conditional,@function\n"
     <<"oresforge_actor_conditional:\n  testq %rdi, %rdi\n  jz .Lac_invalid\n"
     <<"  testq %rsi, %rsi\n  jz .Lac_invalid\n  subq $"<<bytes<<", %rsp\n"
     <<"  movq %rsi, 0(%rsp)\n  movq %rdx, 8(%rsp)\n  movq %rcx, 16(%rsp)\n"
     <<"  movq %r8, 24(%rsp)\n  movq %r9, 32(%rsp)\n  movq %rdi, 40(%rsp)\n";
  auto emit=[&](auto&& self,int index)->void {
    const auto& n=fn.nodes.at(static_cast<std::size_t>(index));
    const auto suffix=std::to_string(index);
    if(n.kind==Kind::Constant||n.kind==Kind::Boolean||n.kind==Kind::Parameter) {
      admit();
      if(n.kind==Kind::Parameter) out<<"  movq "<<8+8*n.value<<"(%rsp), %rax\n";
      else out<<"  movabs $"<<n.value<<", %rax\n";
    } else if(n.kind==Kind::If||n.kind==Kind::Ternary||n.kind==Kind::BoolIf) {
      self(self,n.children[0]); admit();
      out<<"  cmpq $0, "<<slot(n.children[0])<<"\n  je .Lac_else_"<<suffix<<"\n";
      self(self,n.children[1]);
      out<<"  movq "<<slot(n.children[1])<<", %rax\n  jmp .Lac_join_"<<suffix<<"\n.Lac_else_"<<suffix<<":\n";
      self(self,n.children[2]);
      out<<"  movq "<<slot(n.children[2])<<", %rax\n.Lac_join_"<<suffix<<":\n";
    } else if(n.kind==Kind::And||n.kind==Kind::Or) {
      self(self,n.children[0]); admit();
      out<<"  movq "<<slot(n.children[0])<<", %rax\n  testq %rax, %rax\n  "
         <<(n.kind==Kind::And?"je":"jne")<<" .Lac_join_"<<suffix<<"\n";
      self(self,n.children[1]);
      out<<"  movq "<<slot(n.children[1])<<", %rax\n.Lac_join_"<<suffix<<":\n";
    } else if(n.kind==Kind::Not) {
      self(self,n.children[0]); admit();
      out<<"  movq "<<slot(n.children[0])<<", %rax\n  xorq $1, %rax\n";
    } else {
      self(self,n.children[0]);self(self,n.children[1]);admit();
      out<<"  movq "<<slot(n.children[0])<<", %rax\n";
      const auto rhs=slot(n.children[1]);
      switch(n.kind) {
        case Kind::Add:case Kind::Sub:case Kind::Mul:
          out<<"  "<<(n.kind==Kind::Add?"addq":n.kind==Kind::Sub?"subq":"imulq")
             <<" "<<rhs<<", %rax\n  jo .Lac_overflow\n";break;
        case Kind::IntegerXor:case Kind::BooleanXor:case Kind::IntegerAnd:
          out<<"  "<<(n.kind==Kind::IntegerAnd?"andq":"xorq")<<" "<<rhs<<", %rax\n";break;
        default:{
          const char* cc=n.kind==Kind::Less?"l":n.kind==Kind::LessEqual?"le":
            n.kind==Kind::Greater?"g":n.kind==Kind::GreaterEqual?"ge":
            n.kind==Kind::Equal?"e":"ne";
          out<<"  cmpq "<<rhs<<", %rax\n  set"<<cc<<" %al\n  movzbq %al, %rax\n";break;
        }
      }
    }
    out<<"  movq %rax, "<<slot(index)<<"\n";
  };
  emit(emit,fn.result);
  admit(); // terminal publication is independently charged
  out<<"  movq "<<slot(fn.result)<<", %rax\n  movq 0(%rsp), %rdx\n"
     <<"  movq %rax, (%rdx)\n  xorl %eax, %eax\n  jmp .Lac_done\n"
     <<".Lac_denied:\n  movl $1, %eax\n  jmp .Lac_done\n"
     <<".Lac_overflow:\n  movl $2, %eax\n.Lac_done:\n  addq $"<<bytes<<", %rsp\n  ret\n"
     <<".Lac_invalid:\n  movl $3, %eax\n  ret\n"
     <<".size oresforge_actor_conditional, .-oresforge_actor_conditional\n.section .note.GNU-stack,\"\",@progbits\n";
  return out.str();
}
}
