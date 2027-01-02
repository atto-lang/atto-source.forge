#pragma once
// Deterministic C++20 source emission from a validated restricted .atto AST.
// Source bytes are never concatenated into output: only checked AST data.
#include "atto/scalar_parser.hpp"
#include <limits>
#include <optional>
#include <string>

namespace atto::forge::scalar {
inline constexpr std::size_t max_emitted_bytes = 64 * 1024;
// Conditional DAGs are evaluated lazily with a bounded cache per node.
// Only the chosen successor executes; shared nodes and eager sequence
// prefixes execute at most once, in source order. No guest-supplied C++.
[[nodiscard]] inline std::optional<std::string> emit_lazy_cpp(const Parsed& p) {
  if (!validate_ast(p) || !p.trace_steps.empty()) return std::nullopt;
  std::string code = "#include <atto/checked_i64.hpp>\n#include <cstdio>\n#include <cstdlib>\n#include <limits>\n#include <optional>\nint main(){\n";
  auto var=[](std::size_t i){return "v"+std::to_string(i);};
  auto literal=[](i64 n)->std::string{
    return n==std::numeric_limits<i64>::min()?"std::numeric_limits<atto::forge::i64>::min()":std::to_string(n);
  };
  for(std::size_t i=0;i<p.nodes.size();++i){
    const auto& n=p.nodes[i];auto v=var(i);
    auto left=var(n.left)+"()",right=var(n.right)+"()";
    code+="  std::optional<atto::forge::i64> c"+v+";\n  auto "+v+" = [&]() -> atto::forge::i64 {\n    if (c"+v+") return *c"+v+";\n";
    std::string body;
    if(n.op==Op::literal) body="    c"+v+" = "+literal(n.value)+";\n";
    else if(n.op==Op::loop_group){
      for(std::size_t j=0;j<n.states.size();++j)
        body+="    auto state"+std::to_string(j)+" = "+var(n.states[j])+"();\n";
      body+="    for (;;) {\n";
      for(std::size_t j=n.left;j<i;++j)body+="      c"+var(j)+".reset();\n";
      for(std::size_t j=0;j<n.states.size();++j)
        body+="      c"+var(n.states[j])+" = state"+std::to_string(j)+";\n";
      body+="      if ("+right+" == 0) break;\n";
      std::size_t exit_index=0;
      for(std::size_t k=0;k<=n.effects.size();++k){
        while(exit_index<n.exits.size()&&n.exits[exit_index].position==k){
          const auto& x=n.exits[exit_index++];
          body+="      if ("+var(x.condition)+"() != 0) {\n";
          for(std::size_t j=0;j<x.values.size();++j)
            body+="        state"+std::to_string(j)+" = "+var(x.values[j])+"();\n";
          if(x.breaking){
            for(std::size_t j=0;j<n.states.size();++j)
              body+="        c"+var(n.states[j])+" = state"+std::to_string(j)+";\n";
            body+="        break;\n";
          }else body+="        continue;\n";
          body+="      }\n";
        }
        if(k<n.effects.size())body+="      (void)"+var(n.effects[k])+"();\n";
      }
      for(std::size_t j=0;j<n.updates.size();++j)
        body+="      state"+std::to_string(j)+" = "+var(n.updates[j])+"();\n";
      body+="    }\n    c"+v+" = state0;\n";
    }
    else if(n.op==Op::loop_read){
      const auto& group=p.nodes[n.left];auto state=var(group.states[static_cast<std::size_t>(n.value)]);
      body="    (void)"+left+";\n    c"+v+" = *c"+state+";\n";
    }
    else if(n.op==Op::loop_value){
      const auto state=var(n.left),update=var(static_cast<std::size_t>(n.value));
      body="    auto state = "+left+";\n    for (;;) {\n      c"+state+" = state;\n";
      for(std::size_t j=n.left+1;j<i;++j)body+="      c"+var(j)+".reset();\n";
      body+="      if ("+right+" == 0) break;\n      state = "+update+"();\n    }\n    c"+v+" = state;\n";
    }
    else if(n.op==Op::choose)body="    c"+v+" = "+left+" != 0 ? "+right+" : "+var(static_cast<std::size_t>(n.value))+"();\n";
    else if(n.op==Op::copy||n.op==Op::loop_state)body="    c"+v+" = "+left+";\n";
    else if(n.op==Op::sequence)body="    (void)"+left+";\n    c"+v+" = "+right+";\n";
    else if(n.op==Op::narrow)body="    auto a = "+left+";\n    if (a < -2147483648LL || a > 2147483647LL) { std::fputs(\"E_I32_OVERFLOW\\n\", stderr); std::exit(74); }\n    c"+v+" = a;\n";
    else if(n.op==Op::refine)body="    auto a = "+left+";\n    if (a < "+literal(n.value)+" || a > "+literal(n.upper)+") { std::fputs(\"E_REFINEMENT_VIOLATION\\n\", stderr); std::exit(73); }\n    c"+v+" = a;\n";
    else {
      body="    auto a = "+left+";\n";
      if(n.op!=Op::neg&&n.op!=Op::bnot)body+="    auto b = "+right+";\n";
      std::string op;
      switch(n.op){
        case Op::eq:op="==";break;case Op::ne:op="!=";break;
        case Op::lt:op="<";break;case Op::le:op="<=";break;
        case Op::gt:op=">";break;case Op::ge:op=">=";break;
        default:break;
      }
      if(!op.empty())body+="    c"+v+" = a "+op+" b;\n";
      else {
        std::string call;
        switch(n.op){
          case Op::neg:call="checked_neg(a)";break;
          case Op::add:call="checked_add(a,b)";break;
          case Op::sub:call="checked_sub(a,b)";break;
          case Op::mul:call="checked_mul(a,b)";break;
          case Op::div: case Op::rem:
            body+="    if (b == 0) { std::fputs(\"E_DIVZERO\\n\", stderr); std::exit(71); }\n";
            call=n.op==Op::div?"checked_div(a,b)":"checked_rem(a,b)";break;
          case Op::shl: case Op::lshr: case Op::ashr:
            body+="    if (b < 0 || b > 63) { std::fputs(\"E_SHIFT_DISTANCE\\n\", stderr); std::exit(72); }\n";
            call=n.op==Op::shl?"shl_i64(a,b)":n.op==Op::lshr?"lshr_i64(a,b)":"ashr_i64(a,b)";break;
          case Op::bnot:call="bit_not(a)";break;
          case Op::band:call="bit_and(a,b)";break;
          case Op::bor:call="bit_or(a,b)";break;
          case Op::bxor:call="bit_xor(a,b)";break;
          default:return std::nullopt;
        }
        body+="    c"+v+" = atto::forge::"+call+";\n    if (!c"+v+") { std::fputs(\"E_OVERFLOW\\n\", stderr); std::exit(70); }\n";
      }
    }
    code+=body+"    return *c"+v+";\n  };\n";
    if(code.size()>max_emitted_bytes)return std::nullopt;
  }
  code+="  std::printf(\"%lld\\n\", static_cast<long long>("+var(p.root)+"()));\n  return 0;\n}\n";
  if(code.size()>max_emitted_bytes)return std::nullopt;
  return code;
}
[[nodiscard]] inline std::optional<std::string> emit_cpp(const Parsed& p) {
  if (!validate_ast(p)) return std::nullopt;

  if(p.flat_placement){
    const auto& plan=*p.flat_placement;const auto shape=flat_shape(plan);if(!shape)return std::nullopt;
    using K=FlatPlacement::Kind;
    std::string code="#include <cstddef>\n#include <cstdint>\n#include <cstdio>\n#include <memory>\n#include <limits>\n";
    if(!plan.initialization_order.empty()){
      code+="#include <stdint.h>\n#define ATTO_CAPACITY "+std::to_string(plan.widths.size())+"\n";
      code+=R"atto(// A synchronous provider returns nonzero only after transferring one ticket.
// Release consumes a ticket and must not throw, jump or reenter this owner.
#ifdef ATTO_OWNED_SCALAR_STORAGE
extern int atto_acquire(uint32_t, int64_t, uintptr_t *);
extern void atto_release(uintptr_t);
typedef struct { uintptr_t tickets[ATTO_CAPACITY]; uint32_t live; } AttoOwner;
static inline int atto_init(AttoOwner *o, uint32_t slot, int64_t value) {
    if (o->live >= ATTO_CAPACITY || !atto_acquire(slot, value, &o->tickets[o->live])) return 0;
    ++o->live;
    return 1;
}
static inline void atto_drain(AttoOwner *o) {
    while (o->live) atto_release(o->tickets[--o->live]);
}
#else
typedef struct { unsigned char unused; } AttoOwner;
#define atto_init(o,slot,value) (1)
#define atto_drain(o) ((void)(o))
#endif
)atto";
    }
    auto ty=[](std::uint64_t width){return "std::int"+std::to_string(width*8)+"_t";};
    auto literal=[](std::int64_t v)->std::string{
      if(v==std::numeric_limits<std::int64_t>::min())return "std::numeric_limits<std::int64_t>::min()";
      return std::to_string(v)+"LL";
    };
    const auto root=plan.owners.size()-1;
    auto type_name=[&](std::size_t i){return i==root?std::string("AttoFlat"):"AttoNested"+std::to_string(i);};
    for(std::size_t i=0;i<plan.owners.size();++i){
      const auto name=type_name(i);code+="struct "+name+" {\n";
      const auto& fields=plan.owners[i].fields;
      for(std::size_t j=0;j<fields.size();++j){
        const auto& field=fields[j].second;
        // Natural size alignment, never the C ABI's: i386 SysV aligns int64_t to
        // 4, which broke the planned layout (and its static_asserts) on i686.
        code+="  "+(field.kind==layout::Kind::nominal?type_name(field.owner)
                    :"alignas("+std::to_string(field.scalar.size)+") "+ty(field.scalar.size))+" f"+std::to_string(j)+";\n";
      }
      const auto& lay=shape->layouts[i];
      code+="};\nstatic_assert(sizeof("+name+")=="+std::to_string(lay.storage.size)+" && alignof("+name+")=="+std::to_string(lay.storage.align)+");\n";
      for(std::size_t j=0;j<fields.size();++j)code+="static_assert(offsetof("+name+",f"+std::to_string(j)+")=="+std::to_string(lay.fields[j].offset)+");\n";
    }
    auto projection=[&](std::size_t i){
      std::string s;for(auto cell:shape->leaves[i].path){if(!s.empty())s+=".";s+="f"+std::to_string(cell);}return s;
    };
    code+="int main(){\n  alignas(AttoFlat) std::byte storage[sizeof(AttoFlat)];\n  AttoFlat* live=nullptr;\n  [[maybe_unused]] const AttoFlat* slot=nullptr;\n";
    if(!plan.initialization_order.empty())code+="  AttoOwner owner{};\n";
    std::size_t next=0;
    for(const auto& s:plan.steps){
      switch(s.kind){
        case K::construct:
          for(auto slot:plan.initialization_order){
            code+="  if(!atto_init(&owner,"+std::to_string(slot)+","+literal(s.values[slot])+
                  ")){atto_drain(&owner);return 2;}\n";
          }
          code+="  live=std::construct_at(reinterpret_cast<AttoFlat*>(storage)";
          {
            std::size_t cursor=0;
            const auto aggregate=[&](auto&& self,std::size_t index)->std::string{
              std::string out=type_name(index)+"{";
              const auto& fields=plan.owners[index].fields;
              for(std::size_t i=0;i<fields.size();++i){
                if(i)out+=",";
                const auto& field=fields[i].second;
                if(field.kind==layout::Kind::nominal)out+=self(self,field.owner);
                else out+="static_cast<"+ty(field.scalar.size)+">("+literal(s.values[cursor++])+")";
              }
              return out+"}";
            };
            code+=","+aggregate(aggregate,root);
          }
          code+=");\n";break;
        case K::bind:code+="  slot=live;\n";break;
        case K::copy_field:code+="  [[maybe_unused]] const std::int64_t v"+std::to_string(next++)+"=slot->"+projection(s.field)+";\n";break;
        case K::detach:code+="  slot=nullptr;\n";break;
        case K::destroy:
          code+="  std::destroy_at(live); live=nullptr;\n";
          if(!plan.initialization_order.empty())code+="  atto_drain(&owner);\n";
          break;
        case K::free:code+="  // verified storage released at frame exit\n";break;
      }
    }
    code+="  std::printf(\"%lld\\n\", static_cast<long long>(v"+std::to_string(plan.result[0]);
    for(std::size_t i=1;i<plan.result.size();++i)code+="+v"+std::to_string(plan.result[i]);
    code+="));\n  return 0;\n}\n";
    if(code.size()>max_emitted_bytes)return std::nullopt;
    return code;
  }
  if(p.point_placement){
    using K=PointPlacement::Kind;
    std::string code=R"(#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <limits>
struct Point {
  alignas(8) std::int64_t x,y; // natural size alignment on every host (i386: 4)
  Point(std::int64_t a,std::int64_t b) noexcept:x(a),y(b){}
};
static_assert(sizeof(Point)==16 && alignof(Point)==8);
int main(){
  alignas(Point) std::byte storage[sizeof(Point)];
  Point* live=nullptr;
  [[maybe_unused]] const Point* slot=nullptr;
)";
    auto literal=[](std::int64_t value)->std::string{
      if(value==std::numeric_limits<std::int64_t>::min())return "std::numeric_limits<std::int64_t>::min()";
      return std::to_string(value)+"LL";
    };
    std::size_t next=0;
    for(const auto& s:p.point_placement->steps){
      switch(s.kind){
      case K::construct:
        code+="  live=std::construct_at(reinterpret_cast<Point*>(storage),"+literal(s.x)+","+literal(s.y)+");\n";break;
      case K::bind:code+="  slot=live;\n";break;
      case K::copy_field:code+="  [[maybe_unused]] const std::int64_t v"+std::to_string(next++)+"=slot->"+(s.field?"y":"x")+";\n";break;
      case K::detach:code+="  slot=nullptr;\n";break;
      case K::destroy:code+="  std::destroy_at(live); live=nullptr;\n";break;
      case K::free:code+="  // verified storage released at frame exit\n";break;
      }
    }
    code+="  std::printf(\"%lld\\n\", static_cast<long long>(v"+std::to_string(p.point_placement->result[0]);
    if(p.point_placement->result.size()==2)code+="+v"+std::to_string(p.point_placement->result[1]);
    code+="));\n  return 0;\n}\n";
    if(code.size()>max_emitted_bytes)return std::nullopt;
    return code;
  }
  for(const auto& n:p.nodes)if(n.op==Op::choose||n.op==Op::loop_value||n.op==Op::loop_group)return emit_lazy_cpp(p);
  std::string code = R"(#include <atto/checked_i64.hpp>
#include <cstdio>
#include <cstdint>
#include <limits>
#include <optional>
)";
  if (!p.trace_steps.empty()) {
    code += R"(extern "C" std::uint64_t ores_native_telemetry_span_begin(const char*, std::uint64_t);
extern "C" void ores_native_telemetry_span_end(std::uint64_t);
namespace {
struct SpanScope {
  const std::uint64_t token;
  ~SpanScope() { ores_native_telemetry_span_end(token); }
};
}
)";
  }
  code += "int main() {\n";
  // Emit genuine native stack storage and a const pointer read. Names from
  // user source never enter generated C++; the borrow is compiler-authenticated
  // and nonowning, and unref only invalidates this lexical handle.
  if (p.local) {
    const auto initial = p.local->initial == std::numeric_limits<i64>::min()
        ? "std::numeric_limits<atto::forge::i64>::min()"
        : std::to_string(p.local->initial);
    code += "  const atto::forge::i64 __atto_place{" + initial + "};\n";
    code += "  const atto::forge::i64* __atto_borrow = &__atto_place;\n";
    code += "  const atto::forge::i64 __atto_copy = *__atto_borrow;\n";
    code += "  __atto_borrow = nullptr; // non-owning unref, not delete/free\n";
    code += "  std::printf(\"%lld\\n\", static_cast<long long>(__atto_copy));\n";
    code += "  return 0;\n}\n";
    if (code.size() > max_emitted_bytes) return std::nullopt;
    return code;
  }
  std::size_t open_spans = 0;
  if (!p.trace_steps.empty()) {
    code += "  atto::forge::i64 answer = 0;\n";
    for (const auto& operation : p.trace_steps) {
      if (!operation) {
        code += "  }\n";
        --open_spans;
        continue;
      }
      ++open_spans;
      code += "  {\n  const SpanScope span{ores_native_telemetry_span_begin(\"";
      constexpr char hex[] = "0123456789abcdef";
      for (unsigned char byte : *operation) {
        code += "\\x";
        code += hex[byte >> 4];
        code += hex[byte & 15];
      }
      code += "\", " + std::to_string(operation->size()) + ")};\n";
    }
  }
  auto var = [](std::size_t n) { return "v" + std::to_string(n); };
  auto literal = [](i64 value) -> std::string {
    if (value==std::numeric_limits<i64>::min()) return "std::numeric_limits<atto::forge::i64>::min()";
    return std::to_string(value);
  };
  for (std::size_t i = 0; i < p.nodes.size(); ++i) {
    const auto& n = p.nodes[i];
    if (n.op == Op::literal) {
      const auto value = n.value == std::numeric_limits<i64>::min()
          ? "std::numeric_limits<atto::forge::i64>::min()"
          : std::to_string(n.value);
      code += "  std::optional<atto::forge::i64> " + var(i) + "{" + value + "};\n";
    } else if(n.op==Op::copy||n.op==Op::sequence){
      if(n.op==Op::sequence)code+="  (void)"+var(n.left)+";\n";
      code+="  auto "+var(i)+" = "+var(n.op==Op::copy?n.left:n.right)+";\n";
    } else if(n.op==Op::narrow){
      code += "  if (*" + var(n.left) + " < -2147483648LL || *" + var(n.left) + " > 2147483647LL) { std::fputs(\"E_I32_OVERFLOW\\n\", stderr); return 74; }\n";
      code += "  auto " + var(i) + " = " + var(n.left) + ";\n";
    } else if (n.op==Op::refine) {
      code += "  if (*" + var(n.left) + " < " + literal(n.value) +
          " || *" + var(n.left) + " > " + literal(n.upper) +
          ") { std::fputs(\"E_REFINEMENT_VIOLATION\\n\", stderr); return 73; }\n";
      code += "  auto " + var(i) + " = " + var(n.left) + ";\n";
    } else {
      if (n.left >= i || (n.op != Op::neg && n.op != Op::bnot && n.right >= i)) return std::nullopt;
      std::string call;
      if (n.op == Op::shl || n.op == Op::lshr || n.op == Op::ashr) {
        code += "  if (*" + var(n.right) + " < 0 || *" + var(n.right) +
            " > 63) { std::fputs(\"E_SHIFT_DISTANCE\\n\", stderr); return 72; }\n";
      }
      switch (n.op) {
        case Op::bnot:
          call = "bit_not(*" + var(n.left) + ")";
          break;
        case Op::neg:
          call = "checked_neg(*" + var(n.left) + ")";
          break;
        case Op::add:
          call = "checked_add(*" + var(n.left) + ", *" + var(n.right) + ")";
          break;
        case Op::sub:
          call = "checked_sub(*" + var(n.left) + ", *" + var(n.right) + ")";
          break;
        case Op::shl:
          call = "shl_i64(*" + var(n.left) + ", *" + var(n.right) + ")";
          break;
        case Op::lshr:
          call = "lshr_i64(*" + var(n.left) + ", *" + var(n.right) + ")";
          break;
        case Op::ashr:
          call = "ashr_i64(*" + var(n.left) + ", *" + var(n.right) + ")";
          break;
        case Op::band:
          call = "bit_and(*" + var(n.left) + ", *" + var(n.right) + ")";
          break;
        case Op::bor:
          call = "bit_or(*" + var(n.left) + ", *" + var(n.right) + ")";
          break;
        case Op::bxor:
          call = "bit_xor(*" + var(n.left) + ", *" + var(n.right) + ")";
          break;
        case Op::mul:
          call = "checked_mul(*" + var(n.left) + ", *" + var(n.right) + ")";
          break;
        case Op::div:
        case Op::rem:
          code += "  if (*" + var(n.right) +
              " == 0) { std::fputs(\"E_DIVZERO\\n\", stderr); return 71; }\n";
          call = (n.op == Op::div ? "checked_div(*" : "checked_rem(*") +
              var(n.left) + ", *" + var(n.right) + ")";
          break;
        default:
          return std::nullopt;
      }
      code += "  auto " + var(i) + " = atto::forge::" + call + ";\n";
      code += "  if (!" + var(i) +
          ") { std::fputs(\"E_OVERFLOW\\n\", stderr); return 70; }\n";
    }
    if (code.size() > max_emitted_bytes) return std::nullopt;
  }
  if (p.trace_steps.empty()) {
    code += "  std::printf(\"%lld\\n\", static_cast<long long>(*" + var(p.root) + "));\n";
  } else {
    code += "  answer = *" + var(p.root) + ";\n";
    for (std::size_t i = 0; i < open_spans; ++i) code += "  }\n";
    code += "  std::printf(\"%lld\\n\", static_cast<long long>(answer));\n";
  }
  code += "  return 0;\n}\n";
  if (code.size() > max_emitted_bytes) return std::nullopt;
  return code;
}
[[nodiscard]] inline std::optional<std::string> emit_cpp_source(
    std::string_view source) {
  const auto parsed = parse_source(source);
  if (!parsed.ok()) return std::nullopt;
  return emit_cpp(parsed);
}
}  // namespace atto::forge::scalar
