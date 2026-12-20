#pragma once
#include "analyze.hpp"
#include <algorithm>

namespace atto::state_machine_v1 {
// A slot is a checked int parameter index. No guest identifier is emitted as code.
struct PayloadSlot { Name field; std::size_t parameter; bool retained; };
struct Owner {
  Name binding;
  std::size_t state;
  std::vector<PayloadSlot> payload;
  std::size_t predecessor; // index of previous owner, or no_owner for construction
};
inline constexpr std::size_t no_owner = static_cast<std::size_t>(-1);
struct TypedProgram {
  Machine graph;
  std::vector<Name> parameters;
  std::vector<Owner> owners;
  std::size_t result_parameter;
};

class ProgramParser {
  Parser p;
  TypedProgram ir{};
  std::map<std::string,std::size_t> states, arguments, bindings;
  std::set<std::pair<std::size_t,std::size_t>> edges;
  std::size_t live = no_owner;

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
  void bind() {
    const auto dest = p.identifier();
    if (arguments.contains(dest.text) || bindings.contains(dest.text))
      reject("DUPLICATE_BINDING",dest.offset);
    p.expect("=");
    const auto machine = p.identifier();
    if (machine.text != ir.graph.name.text) reject("MACHINE",machine.offset);
    p.expect(".");
    const auto target = p.identifier();
    if (!states.contains(target.text)) reject("UNKNOWN_STATE",target.offset);
    const auto id = states.at(target.text);
    const auto& state = ir.graph.states[id];
    p.expect("(");
    Owner next{dest,id,{},live};
    std::map<std::string,std::size_t> previous;
    if (live == no_owner) {
      if (!state.initial) reject("INITIAL_ONLY",target.offset);
    } else {
      transfer_prefix();
      const auto source = current(p.identifier());
      const auto& old = ir.owners[source];
      if (!edges.contains({old.state,id})) reject("ILLEGAL_EDGE",target.offset);
      for (const auto& slot : old.payload) previous.emplace(slot.field.text,slot.parameter);
    }
    bool comma = live != no_owner;
    for (const auto& field : state.fields) {
      const auto it = previous.find(field.name.text);
      if (it != previous.end()) {
        next.payload.push_back({field.name,it->second,true});
        continue;
      }
      if (comma && !p.take(",")) reject("PAYLOAD_ARITY",p.start);
      if (p.token == ")") reject("PAYLOAD_ARITY",p.start);
      const auto arg = p.identifier();
      if (!arguments.contains(arg.text)) reject("PAYLOAD_TYPE",arg.offset);
      next.payload.push_back({field.name,arguments.at(arg.text),false});
      comma = true;
    }
    if (!p.take(")")) reject("PAYLOAD_ARITY",p.start);
    p.expect(";");
    // Only publish a successor after all checks. Old bindings stay as tombstones.
    live = ir.owners.size();
    bindings.emplace(dest.text,live);
    ir.owners.push_back(std::move(next));
  }
public:
  explicit ProgramParser(std::string_view source) : p(source) {}
  TypedProgram parse() {
    ir.graph = p.declaration();
    validate(ir.graph);
    for (const auto& state : ir.graph.states) {
      states.emplace(state.name.text,states.size());
      for (const auto& f : state.fields)
        if (f.type.text != "int") reject("FIELD_TYPE",f.type.offset);
    }
    for (const auto& e : ir.graph.edges)
      edges.emplace(states.at(e.from.text),states.at(e.to.text));
    p.expect("fnc"); p.expect("main"); p.expect("(");
    do {
      if (arguments.size() == 4) reject("LIMIT",p.start);
      const auto arg = p.identifier();
      if (!arguments.emplace(arg.text,arguments.size()).second)
        reject("DUPLICATE_BINDING",arg.offset);
      ir.parameters.push_back(arg);
      p.expect(":"); p.expect("int");
    } while (p.take(","));
    p.expect(")"); p.expect(":"); p.expect("int"); p.expect("{");
    while (p.take("const")) {
      if (ir.owners.size() >= 256) reject("LIMIT",p.start);
      bind();
    }
    p.expect("return");
    const auto& owner = ir.owners.at(current(p.identifier()));
    p.expect(".");
    const auto field = p.identifier();
    const auto it = std::find_if(owner.payload.begin(),owner.payload.end(),
      [&](const PayloadSlot& slot){return slot.field.text == field.text;});
    if (it == owner.payload.end()) reject("FIELD_ACCESS",field.offset);
    if (!ir.graph.states[owner.state].terminal) reject("UNRESOLVED_OWNER",owner.binding.offset);
    ir.result_parameter = it->parameter;
    p.expect(";"); p.expect("}");
    if (!p.token.empty()) reject("TRAILING",p.start);
    return std::move(ir);
  }
};
} // namespace atto::state_machine_v1
