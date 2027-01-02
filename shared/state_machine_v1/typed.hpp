#pragma once
#include "analyze.hpp"
#include <algorithm>
#include <optional>

namespace atto::state_machine_v1 {
// A slot is a checked int parameter index. No guest identifier is emitted as code.
struct PayloadSlot { Name field; std::size_t parameter; bool retained; };
struct Owner {
  Name binding, operation;
  std::size_t state;
  std::vector<PayloadSlot> payload;
  std::size_t predecessor; // index of previous owner, or no_owner for construction
};
inline constexpr std::size_t no_owner = static_cast<std::size_t>(-1);
struct ErrorSlot { Field field; std::size_t parameter; };
struct ErrorPayload {
  Name type, variant;
  std::vector<ErrorSlot> slots;
};
// A checked result owns one of the two mutually exclusive paths.
// Indices refer to the last original owner and staged successor respectively.
struct TransitionResult {
  std::optional<Name> binding;
  std::size_t original, successor;
  Name operation;
  ErrorPayload error;
  std::vector<Name> transfers;
  // Index into transfers and statically checked identity callable.
  std::map<std::size_t,Name> calls;
  std::optional<Name> consumer;
};
// Postorder tree. Internal nodes test an immutable parameter for zero.
// Leaves contain a fully settled ownership path and its scalar projection.
struct Decision {
  std::size_t condition=no_owner, zero=no_owner, nonzero=no_owner;
  std::size_t result=no_owner;
  bool exits=false;
  std::vector<Owner> owners;
  std::optional<TransitionResult> transition;
};
struct OwnerJoin {
  Name binding;
  std::size_t state;
  // Decision index and incoming owner index before the common suffix.
  std::vector<std::pair<std::size_t,std::size_t>> inputs;
};
struct TypedProgram {
  std::optional<OwnerJoin> join; // First join for v1 consumers.
  std::vector<OwnerJoin> joins; // Source order, indexed against final leaves.
  std::vector<Decision> decisions;
  Machine graph;
  std::vector<Name> parameters, parameter_types;
  Name result_type;
  std::set<std::string> types{"int"};
  std::vector<Owner> owners;
  std::size_t result_parameter=no_owner;
  std::size_t condition = no_owner, else_result = no_owner;
  std::vector<Owner> else_owners;
  std::optional<Name> failure;
  std::optional<TransitionResult> transition;
};

class ProgramParser {
  Parser p;
  TypedProgram ir{};
  enum class Mode { Tail, Value, Statement };
  bool exits_callable = false;
  std::optional<Name> join_target;
  bool return_marker() {
    bool present=false;
    while (p.take("return") || p.take("^")) present=true;
    return present;
  }
  bool conditional_binding() const {
    Parser look=p;
    if (!look.take("const")) return false;
    look.identifier();
    return look.take("=") && look.token=="if";
  }
  std::map<std::string,std::size_t> states, arguments, bindings;
  std::map<std::pair<std::size_t,std::size_t>,std::set<std::string>> edges;
  std::map<std::string,std::size_t> operations;
  std::map<std::string,std::string> guards;
  std::map<std::string,std::map<std::string,std::vector<Field>>> errors;
  std::map<std::string,Edge> failures;
  void error_enum() {
    const auto type=p.identifier();
    if (type.text=="NonZeroGuardError" || ir.types.contains(type.text) ||
        !errors.try_emplace(type.text).second) reject("DUPLICATE_TYPE",type.offset);
    auto& variants=errors.at(type.text);
    p.expect("as");
    do {
      auto tag=p.identifier();
      p.expect("(");
      if (!variants.try_emplace(tag.text).second) reject("DUPLICATE_VARIANT",tag.offset);
      auto& fields=variants.at(tag.text);
      std::set<std::string> names;
      do {
        if (fields.size()>=64) reject("LIMIT",p.start);
        Field field{p.identifier(),p.identifier()};
        if (!ir.types.contains(field.type.text)) reject("ERROR_FIELD_TYPE",field.type.offset);
        if (!names.insert(field.name.text).second) reject("DUPLICATE_FIELD",field.name.offset);
        fields.push_back(field);
      } while (p.take(","));
      p.expect(")"); p.expect(";");
    } while (!p.take("end"));
  }
  std::size_t live = no_owner;

  struct ResultType { Name next, original, error; };
  std::optional<ResultType> annotation(Parser& input) const {
    Parser look=input;
    if (!look.take("TransitionResult") || !look.take("<")) return {};
    auto state=[&] {
      const auto machine=look.identifier();
      if (machine.text!=ir.graph.name.text) reject("RESULT_MACHINE",machine.offset);
      look.expect("<");
      auto name=look.identifier();
      look.expect(">");
      return name;
    };
    auto next=state(); look.expect(",");
    auto original=state(); look.expect(",");
    auto error=look.identifier(); look.expect(">");
    input=look;
    return ResultType{next,original,error};
  }
  void check_result(const ResultType& type) const {
    const auto& result=*ir.transition;
    if (type.next.text!=ir.graph.states.at(operations.at(result.operation.text)).name.text)
      reject("RESULT_SUCCESSOR",type.next.offset);
    if (type.original.text!=ir.graph.states.at(ir.owners.at(result.original).state).name.text)
      reject("RESULT_ORIGINAL",type.original.offset);
    if (type.error.text!=result.error.type.text) reject("RESULT_ERROR",type.error.offset);
  }
  std::map<std::string,ResultType> forwarders;
  struct Consumer { ResultType input; Name output, arg; Parser body; };
  std::map<std::string,Consumer> consumers;

  // Check a consumer independently of main, including unreachable helpers.
  // Symbolic slots describe types only. At a call the same arm checker uses
  // the caller's real frozen payload slots, without access to caller names.
  void validate_consumer(const Consumer& fn, const Edge& edge) {
    auto frame=*this;
    frame.ir.result_type=fn.output;
    frame.bindings.emplace(fn.arg.text,no_owner);
    frame.live=0;
    auto owner=[&](const Name& state) {
      Owner o{fn.arg,edge.operation,states.at(state.text),{},no_owner};
      for (const auto& field:ir.graph.states.at(o.state).fields) {
        o.payload.push_back({field.name,frame.ir.parameter_types.size(),false});
        frame.ir.parameter_types.push_back(field.type);
      }
      return o;
    };
    auto original=owner(edge.from);
    auto next=owner(edge.to);
    ErrorPayload error{edge.error_type,edge.variant,{}};
    auto add=[&](const Field& field) {
      error.slots.push_back({field,frame.ir.parameter_types.size()});
      frame.ir.parameter_types.push_back(field.type);
    };
    if (edge.error_type.text.empty()) add({{"int",0},{"rejected_value",0}});
    else for (const auto& field:errors.at(edge.error_type.text).at(edge.variant.text)) add(field);
    frame.ir.owners.push_back(std::move(original));
    frame.ir.transition=TransitionResult{fn.arg,0,1,edge.operation,error,{},{},{}};
    auto success=frame;
    success.ir.owners[0]=std::move(next);
    success.arm_binding(false);
    frame.p=success.p;
    frame.arm_binding(true);
    p=frame.p;
    p.expect("end"); p.expect(";"); p.expect("}");
  }
  void helper(Name name) {
    if (consumers.contains(name.text) || forwarders.contains(name.text) || name.text=="match" || name.text==ir.graph.name.text || name.text=="take" || name.text=="rt")
      reject("DUPLICATE_BINDING",name.offset);
    p.expect("(");
    transfer_prefix();
    const auto arg=p.identifier();
    p.expect(":");
    const auto input=annotation(p);
    if (!input) reject("RESULT_SIGNATURE",p.start);
    p.expect(")"); p.expect(":");
    const auto output=annotation(p);
    if (output && (output->next.text!=input->next.text ||
        output->original.text!=input->original.text || output->error.text!=input->error.text))
      reject("RESULT_SIGNATURE",name.offset);
    // Validate even uncalled functions against a real guarded edge.
    const Edge* compatible=nullptr;
    for (const auto& edge : ir.graph.edges) {
      if (edge.nonzero.text.empty()) continue;
      const auto error=edge.error_type.text.empty() ? "NonZeroGuardError" : edge.error_type.text;
      if (edge.from.text==input->original.text && edge.to.text==input->next.text &&
          error==input->error.text) { compatible=&edge; break; }
    }
    if (!compatible) reject("RESULT_SIGNATURE",name.offset);
    if (!output) {
      const auto scalar=p.identifier();
      if (!ir.types.contains(scalar.text)) reject("RESULT_SIGNATURE",scalar.offset);
      p.expect("{"); return_marker(); p.expect("match");
      transfer_prefix();
      const auto value=p.identifier();
      if (value.text!=arg.text) reject("RESULT_BINDING",value.offset);
      p.expect("over");
      Consumer fn{*input,scalar,arg,p};
      validate_consumer(fn,*compatible);
      consumers.emplace(name.text,fn);
      return;
    }
    p.expect("{");
    return_marker();
    transfer_prefix();
    const auto returned=p.identifier();
    if (returned.text!=arg.text) reject("RESULT_BINDING",returned.offset);
    p.expect(";"); p.expect("}");
    forwarders.emplace(name.text,*input);
  }
  bool guarded_binding() const {
    Parser look=p;
    if (!look.take("const")) return false;
    if (annotation(look)) return true;
    look.identifier();
    return look.take("=") && look.take(ir.graph.name.text) &&
           look.take(".") && guards.contains(std::string(look.token));
  }
  void transfer_prefix() {
    if (p.token == "rt") reject("USE_TAKE_BANG",p.start);
    if (p.token != "take") reject("MISSING_TAKE",p.start);
    const auto bang = p.start + 4;
    p.next();
    if (p.start != bang || p.token != "!") reject("TAKE_SYNTAX",bang);
    const auto after = bang+1;
    if (after >= p.source.size() ||
        std::string_view(" \r\t\n").find(p.source[after]) == std::string_view::npos)
      reject("TAKE_SYNTAX",after);
    p.next();
  }
  std::size_t current(Name owner) const {
    const auto it = bindings.find(owner.text);
    if (it == bindings.end()) reject("UNKNOWN_OWNER",owner.offset);
    if (it->second != live) reject("MOVED",owner.offset);
    return live;
  }
  void bind(bool checked=false, const Name* implicit=nullptr) {
    if (ir.owners.size()>=256) reject("LIMIT",p.start);
    const auto dest = checked ? Name{"",p.start} : (implicit ? *implicit : p.identifier());
    if (arguments.contains(dest.text) || bindings.contains(dest.text) ||
        (ir.failure && ir.failure->text==dest.text))
      reject("DUPLICATE_BINDING",dest.offset);
    if (!checked && !implicit) p.expect("=");
    const auto machine = p.identifier();
    if (machine.text != ir.graph.name.text) reject("MACHINE",machine.offset);
    p.expect(".");
    const auto target = p.identifier();
    const bool named = operations.contains(target.text);
    if (!named && !states.contains(target.text)) reject("UNKNOWN_STATE",target.offset);
    if (checked != guards.contains(target.text))
      reject(checked ? "INFALLIBLE" : "UNHANDLED_FAILURE",target.offset);
    const auto id = named ? operations.at(target.text) : states.at(target.text);
    const auto& state = ir.graph.states[id];
    p.expect("(");
    Owner next{dest,target,id,{},live};
    std::map<std::string,std::size_t> previous;
    if (live == no_owner) {
      if (named || !state.initial) reject("INITIAL_ONLY",target.offset);
    } else {
      transfer_prefix();
      const auto source = current(p.identifier());
      const auto& old = ir.owners[source];
      const auto edge = edges.find({old.state,id});
      if (edge == edges.end()) reject("ILLEGAL_EDGE",target.offset);
      if (!edge->second.contains(named ? target.text : std::string{}))
        reject("WRONG_OPERATION",target.offset);
      for (const auto& slot : old.payload) previous.emplace(slot.field.text,slot.parameter);
    }
    bool comma = live != no_owner;
    for (const auto& field : state.fields) {
      const auto it = previous.find(field.name.text);
      if (it != previous.end()) {
        if (ir.parameter_types.at(it->second).text != field.type.text)
          reject("RETAIN_TYPE",field.name.offset);
        next.payload.push_back({field.name,it->second,true});
        continue;
      }
      if (comma && !p.take(",")) reject("PAYLOAD_ARITY",p.start);
      if (p.token == ")") reject("PAYLOAD_ARITY",p.start);
      const auto arg = p.identifier();
      if (ir.failure && arg.text==ir.failure->text) {
        if (!p.take(".")) reject("ERROR_FIELD",arg.offset);
        const auto& slots=ir.transition->error.slots;
        const auto it=std::find_if(slots.begin(),slots.end(),[&](const ErrorSlot& slot) {
          return slot.field.name.text==p.token;
        });
        if (it==slots.end()) reject("ERROR_FIELD",p.start);
        p.next();
        if (field.type.text!=it->field.type.text) reject("PAYLOAD_TYPE",arg.offset);
        next.payload.push_back({field.name,it->parameter,false});
        comma=true;
        continue;
      }
      if (!arguments.contains(arg.text) ||
          ir.parameter_types.at(arguments.at(arg.text)).text != field.type.text) reject("PAYLOAD_TYPE",arg.offset);
      next.payload.push_back({field.name,arguments.at(arg.text),false});
      comma = true;
    }
    if (!p.take(")")) reject("PAYLOAD_ARITY",p.start);
    if (checked) {
      for (const auto& slot : next.payload)
        if (slot.field.text==guards.at(target.text)) ir.condition=slot.parameter;
      if (ir.condition==no_owner) reject("GUARD_FIELD",target.offset);
    } else p.expect(";");
    // Only publish a successor after all checks. Old bindings stay as tombstones.
    live = ir.owners.size();
    if (!checked) bindings.emplace(dest.text,live);
    ir.owners.push_back(std::move(next));
  }
public:
  static bool starts_machine(std::string_view source) {
    // Limit lookahead without imposing machine limits on ordinary files.
    Parser look(source.substr(0,65536));
    while (look.take("define")) {
      if (look.token=="state_machine") return true;
      const auto end=look.token=="distinct" ? ";" : "end";
      if (look.token!="distinct" && look.token!="enum") return false;
      while (!look.token.empty() && !look.take(end)) look.next();
    }
    return false;
  }
  explicit ProgramParser(std::string_view source) : p(source) {}
  TypedProgram parse() {
    while (p.token == "define") {
      const Parser saved = p;
      p.next();
      if (p.take("enum")) { error_enum(); continue; }
      if (!p.take("distinct")) { p = saved; break; }
      const auto type = p.identifier();
      if (type.text=="NonZeroGuardError" || errors.contains(type.text) || !ir.types.insert(type.text).second) reject("DUPLICATE_TYPE",type.offset);
      p.expect("="); p.expect("int"); p.expect(";");
    }
    ir.graph = p.declaration();
    if (ir.graph.name.text=="NonZeroGuardError" || errors.contains(ir.graph.name.text) || ir.types.contains(ir.graph.name.text)) reject("DUPLICATE_TYPE",ir.graph.name.offset);
    validate(ir.graph);
    for (const auto& state : ir.graph.states) {
      states.emplace(state.name.text,states.size());
      for (const auto& f : state.fields)
        if (!ir.types.contains(f.type.text)) reject("FIELD_TYPE",f.type.offset);
    }
    for (const auto& e : ir.graph.edges) {
      // Retention is implicit by field name, even on edges unused by main.
      const auto& src=ir.graph.states.at(states.at(e.from.text));
      const auto& dst=ir.graph.states.at(states.at(e.to.text));
      for (const auto& a : src.fields)
        for (const auto& b : dst.fields)
          if (a.name.text==b.name.text && a.type.text!=b.type.text)
            reject("RETAIN_TYPE",b.name.offset);
      if (!e.error_type.text.empty()) {
        if (!errors.contains(e.error_type.text)) reject("ERROR_TYPE",e.error_type.offset);
        const auto& variants=errors.at(e.error_type.text);
        if (!variants.contains(e.variant.text)) reject("ERROR_VARIANT",e.variant.offset);
        const auto& fields=variants.at(e.variant.text);
        if (fields.size()!=e.sources.size()) reject("ERROR_ARITY",e.variant.offset);
        for (std::size_t i=0;i<fields.size();++i)
          for (const auto& f : src.fields)
            if (f.name.text==e.sources[i].text && f.type.text!=fields[i].type.text)
              reject("ERROR_PAYLOAD_TYPE",e.sources[i].offset);
        failures.emplace(e.operation.text,e);
      }
      if (!e.nonzero.text.empty()) guards.emplace(e.operation.text,e.nonzero.text);
      const auto to = states.at(e.to.text);
      edges[{states.at(e.from.text),to}].insert(e.operation.text);
      if (!e.operation.text.empty()) operations.emplace(e.operation.text,to);
    }
    p.expect("fnc");
    while (!p.take("main")) {
      if (forwarders.size()+consumers.size()>=64) reject("LIMIT",p.start);
      helper(p.identifier());
      p.expect("fnc");
    }
    p.expect("(");
    do {
      if (arguments.size() == 4) reject("LIMIT",p.start);
      const auto arg = p.identifier();
      if (!arguments.emplace(arg.text,arguments.size()).second)
        reject("DUPLICATE_BINDING",arg.offset);
      ir.parameters.push_back(arg);
      p.expect(":");
      auto type = p.identifier();
      if (!ir.types.contains(type.text)) reject("PARAMETER_TYPE",type.offset);
      ir.parameter_types.push_back(type);
    } while (p.take(","));
    p.expect(")"); p.expect(":");
    ir.result_type = p.identifier();
    if (!ir.types.contains(ir.result_type.text)) reject("RESULT_TYPE",ir.result_type.offset);
    p.expect("{");
    bindings_until_exit(true);
    if (guarded_binding()) {
      guarded_result();
      p.expect("}");
      if (!p.token.empty()) reject("TRAILING",p.start);
      return std::move(ir);
    }
    const bool binding = conditional_binding();
    Name result{"",0};
    if (binding) {
      p.expect("const");
      result=p.identifier();
      if (bindings.contains(result.text) || arguments.contains(result.text))
        reject("DUPLICATE_BINDING",result.offset);
      p.expect("=");
    }
    const bool outer = !binding && return_marker();
    if (!binding && p.take("match")) {
      transition_match();
    } else if (p.take("if")) {
      std::vector<Decision> tree;
      const auto scope=bindings;
      if (binding) join_target=result;
      conditional(tree,1,binding || outer,false);
      ir.decisions=std::move(tree);
      // The tree is authoritative. Do not expose a leftover first-arm match.
      ir.condition=ir.result_parameter=ir.else_result=no_owner;
      ir.owners.clear(); ir.else_owners.clear(); ir.transition.reset(); ir.failure.reset();
      if (binding) {
        p.expect(";");
        if (resolve_join(scope,result)) {
          p.expect("}");
          if (!p.token.empty()) reject("TRAILING",p.start);
          return std::move(ir);
        }
        return_marker();
        const auto returned=p.identifier();
        if (returned.text!=result.text) {
          // An explicit arm return bypasses this continuation.
          if (!arguments.contains(returned.text)) reject("RESULT_BINDING",returned.offset);
          const auto slot=arguments.at(returned.text);
          if (ir.parameter_types.at(slot).text!=ir.result_type.text)
            reject("RESULT_TYPE",returned.offset);
          for (auto& node:ir.decisions)
            if (node.condition==no_owner && !node.exits) node.result=slot;
        }
        p.expect(";");
      } else p.take(";");
    } else finish_path(Mode::Tail);
    p.expect("}");
    if (!p.token.empty()) reject("TRAILING",p.start);
    return std::move(ir);
  }
private:
  bool resolve_join(std::map<std::string,std::size_t> scope, Name& dest) {
    // Keep history outside parser forks. Each path records which owners
    // reached earlier joins, even when it returns during a later arm.
    std::vector<OwnerJoin> history;
    using Path = std::vector<std::size_t>;
    std::vector<Path> paths(ir.decisions.size());
    bool settled=false;
    while (true) {
      bool scalar=false;
      std::optional<std::size_t> state;
      for (const auto& node:ir.decisions) {
        if (node.condition!=no_owner || node.exits) continue;
        if (node.result!=no_owner) { scalar=true; continue; }
        const auto incoming=node.owners.back().state;
        if (state && incoming!=*state) reject("JOIN_STATE",dest.offset);
        state=incoming;
      }
      if (!state) break; // The caller handles a final scalar binding.
      if (scalar) reject("JOIN_KIND",dest.offset);
      history.push_back({dest,*state,{}});
      const auto start=p;
      auto previous=std::move(ir.decisions);
      std::vector<Decision> tree;
      std::vector<Path> expanded;
      std::vector<std::size_t> roots;
      std::optional<Name> next;
      decltype(bindings) next_scope;
      std::vector<unsigned> depth(previous.size());
      for (auto i=previous.size();i-- > 0;) {
        const auto& node=previous[i];
        if (node.condition!=no_owner)
          depth[node.zero]=depth[node.nonzero]=depth[i]+1;
      }
      for (std::size_t i=0;i<previous.size();++i) {
        auto& node=previous[i];
        auto& path=paths[i];
        if (node.condition!=no_owner) {
          node.zero=roots.at(node.zero);
          node.nonzero=roots.at(node.nonzero);
          append(tree,std::move(node),dest.offset);
        } else if (node.exits) {
          append(tree,std::move(node),dest.offset);
        } else {
          p=start;
          bindings=scope;
          for (auto& entry:bindings) entry.second=no_owner;
          live=node.owners.size()-1;
          path.push_back(live);
          bindings.emplace(dest.text,live);
          ir.owners=std::move(node.owners);
          ir.owners.at(live).binding=dest;
          ir.result_parameter=no_owner;
          exits_callable=success_exit=false;
          join_target.reset();
          bindings_until_exit(true);
          if (conditional_binding()) {
            p.expect("const");
            next=p.identifier();
            if (bindings.contains(next->text) || arguments.contains(next->text))
              reject("DUPLICATE_BINDING",next->offset);
            p.expect("="); p.expect("if");
            join_target=next;
            next_scope=bindings;
            conditional(tree,depth[i]+1,true,false);
            p.expect(";");
          } else {
            const auto at=p.start;
            const bool bound=guarded_binding();
            if (!bound) return_marker();
            if (bound || p.take("match")) {
              if (depth[i]>=8) reject("LIMIT",at);
              if (bound) guarded_result();
              else transition_match();
              append_match(tree,true,at);
            } else {
              finish_path(Mode::Tail);
              node.result=ir.result_parameter;
              node.owners=std::move(ir.owners);
              append(tree,std::move(node),dest.offset);
            }
          }
          ir.condition=ir.result_parameter=ir.else_result=no_owner;
          ir.owners.clear(); ir.else_owners.clear();
          ir.transition.reset(); ir.failure.reset();
        }
        roots.push_back(tree.size()-1);
        expanded.resize(tree.size(),path);
      }
      ir.decisions=std::move(tree);
      paths=std::move(expanded);
      if (!next) { settled=true; break; }
      dest=*next;
      scope=std::move(next_scope);
    }
    for (std::size_t i=0;i<paths.size();++i) {
      if (ir.decisions[i].condition!=no_owner) continue;
      for (std::size_t j=0;j<paths[i].size();++j)
        history[j].inputs.emplace_back(i,paths[i][j]);
    }
    if (!history.empty()) ir.join=history.front();
    ir.joins=std::move(history);
    ir.result_parameter=no_owner;
    return settled;
  }
  static std::size_t append(std::vector<Decision>& tree, Decision node, std::size_t at) {
    if (tree.size()>=127) reject("LIMIT",at);
    tree.push_back(std::move(node));
    return tree.size()-1;
  }
  std::size_t conditional(std::vector<Decision>& tree, unsigned depth, bool value_only, bool exits) {
    if (depth>8) reject("LIMIT",p.start);
    const auto guard=p.identifier();
    if (!arguments.contains(guard.text) || ir.parameter_types.at(arguments.at(guard.text)).text!="int")
      reject("GUARD_TYPE",guard.offset);
    Decision test;
    test.condition=arguments.at(guard.text);
    p.expect("eq"); p.expect("0");
    const bool statement=p.take("do");
    if (statement && value_only) reject("STATEMENT_VALUE",p.start);
    if (!statement) p.expect("then");
    const auto mode=statement ? Mode::Statement : Mode::Value;
    // Fork before either branch can move an owner or introduce a binding.
    auto alternate=*this;
    test.zero=branch(tree,depth,mode,exits);
    p.expect("else");
    alternate.p=p;
    test.nonzero=alternate.branch(tree,depth,mode,exits);
    p=alternate.p;
    p.expect("fi");
    return append(tree,std::move(test),guard.offset);
  }
  std::size_t append_match(std::vector<Decision>& tree, bool exit, std::size_t at) {
    Decision test;
    test.condition=ir.condition;
    test.zero=append(tree,{no_owner,no_owner,no_owner,ir.result_parameter,
                           exit || exits_callable,std::move(ir.owners),ir.transition},at);
    test.nonzero=append(tree,{no_owner,no_owner,no_owner,ir.else_result,
                              exit || success_exit,std::move(ir.else_owners),ir.transition},at);
    return append(tree,std::move(test),at);
  }
  std::size_t branch(std::vector<Decision>& tree, unsigned depth, Mode mode, bool exits) {
    bindings_until_exit();
    const auto saved=p;
    const bool marker=return_marker();
    if (p.take("if")) {
      if (mode==Mode::Statement && !marker) {
        Parser look=p;
        look.identifier(); look.expect("eq"); look.expect("0");
        if (look.token!="do") reject("RETURN_REQUIRED",saved.start);
      }
      const auto index=conditional(tree,depth+1,marker || mode==Mode::Value,exits || marker);
      p.take(";");
      return index;
    }
    if (p.take("match")) {
      if (mode==Mode::Statement && !marker) reject("RETURN_REQUIRED",saved.start);
      // An exit in either match arm would bypass an outer continuation.
      transition_match();
      return append_match(tree,exits || marker,saved.start);
    }
    if (join_target && !marker && !exits && mode==Mode::Value) {
      Parser look=p;
      bool call=false;
      if (look.take(ir.graph.name.text) && look.take(".")) {
        look.identifier();
        call=look.token=="(";
      }
      if (call || p.token=="take" || p.token=="rt") {
        if (call) bind(false,&*join_target);
        else {
          transfer_prefix();
          current(p.identifier());
          p.expect(";");
        }
        return append(tree,{no_owner,no_owner,no_owner,no_owner,false,
                            std::move(ir.owners),{}},saved.start);
      }
    }
    p=saved;
    finish_path(mode);
    return append(tree,{no_owner,no_owner,no_owner,ir.result_parameter,
                        exits || exits_callable,std::move(ir.owners),{}},saved.start);
  }
  bool success_exit=false;
  void arm_binding(bool recovery) {
    p.expect("on");
    if (!p.take(recovery ? "Failure" : "Success")) reject("OUTCOME_ARM",p.start);
    p.expect("(");
    auto name=p.identifier();
    if (bindings.contains(name.text) || arguments.contains(name.text))
      reject("DUPLICATE_BINDING",name.offset);
    if (recovery) {
      p.expect(",");
      if (!p.take("_")) {
        auto error=p.identifier();
        if (error.text==name.text || arguments.contains(error.text) || bindings.contains(error.text))
          reject("DUPLICATE_BINDING",error.offset);
        ir.failure=error;
      }
    }
    p.expect(")"); p.expect("->"); p.expect("{");
    ir.owners.at(live).binding=name;
    bindings.emplace(name.text,live);
    bindings_until_exit();
    finish_path(Mode::Value);
    p.expect("}");
  }
  void guarded_result() {
    p.expect("const");
    const auto type=annotation(p);
    const auto result=p.identifier();
    if (arguments.contains(result.text) || bindings.contains(result.text))
      reject("DUPLICATE_BINDING",result.offset);
    p.expect("=");
    transition_match(result,type);
  }
  void transition_match(std::optional<Name> result=std::nullopt,
                        std::optional<ResultType> type=std::nullopt) {
    if (live==no_owner) reject("UNKNOWN_OWNER",p.start);
    // Stage a successor on a separate path. Never publish it to the failure arm.
    auto success=*this;
    success.bind(true);
    const auto& op=success.ir.owners.back().operation;
    ErrorPayload error{{"NonZeroGuardError",op.offset},{"",op.offset},{}};
    if (failures.contains(op.text)) {
      const auto& edge=failures.at(op.text);
      const auto& slots=ir.owners.at(live).payload;
      const auto& fields=errors.at(edge.error_type.text).at(edge.variant.text);
      error.type=edge.error_type;
      error.variant=edge.variant;
      for (std::size_t i=0;i<fields.size();++i) {
        const auto& name=edge.sources.at(i);
        const auto source=std::find_if(slots.begin(),slots.end(),[&](const auto& slot) {
          return slot.field.text==name.text;
        });
        if (source==slots.end()) reject("ERROR_SOURCE",name.offset);
        error.slots.push_back({fields[i],source->parameter});
      }
    } else {
      error.slots.push_back({{{"int",op.offset},{"rejected_value",op.offset}},success.ir.condition});
    }
    ir.transition=TransitionResult{result,live,success.live,op,error,{},{},{}};
    if (type) check_result(*type);
    if (result) {
      // The only permitted intervening statements transfer the entire result.
      success.p.expect(";");
      auto current_result=*result;
      auto reserve=[&](const Name& name) {
        success.bindings.emplace(name.text,no_owner);
        bindings.emplace(name.text,no_owner);
      };
      reserve(current_result);
      while (success.p.take("const")) {
        if (ir.transition->transfers.size()>=256) reject("LIMIT",success.p.start);
        if (auto t=annotation(success.p)) check_result(*t);
        const auto dest=success.p.identifier();
        if (bindings.contains(dest.text) || arguments.contains(dest.text))
          reject("DUPLICATE_BINDING",dest.offset);
        success.p.expect("=");
        const bool call=forwarders.contains(std::string(success.p.token));
        if (call) {
          const auto function=success.p.identifier();
          if (arguments.contains(function.text) || bindings.contains(function.text))
            reject("RESULT_BINDING",function.offset);
          check_result(forwarders.at(function.text));
          ir.transition->calls.emplace(ir.transition->transfers.size(),function);
          success.p.expect("(");
        }
        if (!call && success.p.token!="take" && success.p.token!="rt")
          reject("UNHANDLED_FAILURE",success.p.start);
        success.transfer_prefix();
        const auto from=success.p.identifier();
        if (from.text!=current_result.text) reject("RESULT_BINDING",from.offset);
        if (call) success.p.expect(")");
        success.p.expect(";");
        reserve(dest);
        ir.transition->transfers.push_back(dest);
        current_result=dest;
      }
      success.return_marker();
      if (consumers.contains(std::string(success.p.token))) {
        const auto function=success.p.identifier();
        if (bindings.contains(function.text) || arguments.contains(function.text))
          reject("RESULT_BINDING",function.offset);
        const auto& fn=consumers.at(function.text);
        check_result(fn.input);
        if (fn.output.text!=ir.result_type.text) reject("RESULT_TYPE",function.offset);
        success.p.expect("("); success.transfer_prefix();
        const auto value=success.p.identifier();
        if (value.text!=current_result.text) reject("RESULT_BINDING",value.offset);
        success.p.expect(")"); success.p.expect(";");
        const auto resume=success.p;
        ir.transition->consumer=function;
        success.p=fn.body;
        arguments.clear(); success.arguments.clear();
        bindings.clear(); success.bindings.clear();
        reserve(fn.arg);
        success.arm_binding(false);
        p=success.p;
        ir.condition=success.ir.condition;
        arm_binding(true);
        p.expect("end"); p.expect(";"); p.expect("}");
        ir.else_result=success.ir.result_parameter;
        ir.else_owners=std::move(success.ir.owners);
        p=resume;
        return;
      }
      if (!success.p.take("match")) reject("UNHANDLED_FAILURE",success.p.start);
      success.transfer_prefix();
      const auto used=success.p.identifier();
      if (used.text!=current_result.text) reject("RESULT_BINDING",used.offset);
    }
    success.p.expect("over");
    success.arm_binding(false);
    success_exit=success.exits_callable;
    p=success.p;
    // Transfer the original payload under a fresh name. Keep the source
    // binding as a tombstone even though the state and revision are unchanged.
    bindings.at(ir.owners.at(live).binding.text)=no_owner;
    ir.condition=success.ir.condition;
    arm_binding(true);
    p.expect("end"); p.expect(";");
    // All scalar emitters select owners on zero and else_owners on nonzero.
    ir.else_result=success.ir.result_parameter;
    ir.else_owners=std::move(success.ir.owners);
  }
  void bindings_until_exit(bool allow_result=false) {
    while (!(allow_result && (conditional_binding() || guarded_binding())) && p.take("const")) {
      bind();
    }
  }
  void finish_path(Mode mode) {
    // Only terminal projections occur here. An explicit arm return
    // exits the callable. Imperative exits must explicitly leave main.
    if (mode != Mode::Tail) {
      const bool marker=return_marker();
      exits_callable=marker;
      if (mode==Mode::Statement && !marker) reject("RETURN_REQUIRED",p.start);
    }
    if (p.token=="else" || p.token=="fi") reject("MISSING_RESULT",p.start);
    const auto& owner = ir.owners.at(current(p.identifier()));
    p.expect(".");
    const auto field = p.identifier();
    const auto it = std::find_if(owner.payload.begin(),owner.payload.end(),
      [&](const PayloadSlot& slot){return slot.field.text == field.text;});
    if (it == owner.payload.end()) reject("FIELD_ACCESS",field.offset);
    if (!ir.graph.states[owner.state].terminal) reject("UNRESOLVED_OWNER",owner.binding.offset);
    if (ir.parameter_types.at(it->parameter).text != ir.result_type.text)
      reject("RESULT_TYPE",field.offset);
    ir.result_parameter = it->parameter;
    if (mode==Mode::Value) p.take(";");
    else p.expect(";");
  }
};
} // namespace atto::state_machine_v1
