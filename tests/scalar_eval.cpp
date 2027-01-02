#include "atto/scalar_eval.hpp"
#include <cassert>
#include <limits>
#include <string>
using namespace atto::forge;
using namespace atto::forge::scalar;
static std::string program(const std::string& expr) {
  return "pub fnc main(): int { return " + expr + "; }";
}
int main() {
  // Nonterminal nested branches must converge on the same lazy continuation.
  for(const auto* source:{
    "pub fnc main():int {if 1 == 1 then if 0 == 1 then return Integer.div_trunc(1,0); fi fi return 42;}",
    "pub fnc main():int {if 1 == 0 then if Integer.div_trunc(1,0) == 0 then return 0; fi fi return 42;}",
    "pub fnc main():int {if 1 == 1 then if 1 == 1 then return 42; fi else return Integer.div_trunc(1,0); fi return Integer.div_trunc(1,0);}",
    "pub fnc main():int {if 1 == 0 then return Integer.div_trunc(1,0); else if 0 == 1 then return Integer.div_trunc(1,0); fi fi return 42;}"
  }){const auto r=evaluate_source(source);if(!r.ok()||r.value!=42)return 1;}
  if(evaluate_source("pub fnc main():int {if 1 == 1 then if 0 == 1 then return 0; fi fi return Integer.div_trunc(1,0);}").error!=EvalError::divide_by_zero)return 1;
  for(const auto* source:{
    "pub fnc main():int {if 1 == 1 then return 42; fi return Integer.div_trunc(1,0);}",
    "pub fnc main():int {if 1 == 0 then return Integer.div_trunc(1,0); fi return 42;}",
    "pub fnc main():int {if 1 == 0 then return 0; fi if 2 == 2 then return 42; fi return Integer.div_trunc(1,0);}",
    "pub fnc pick(int x):int {if x == 1 then if x > 0 then return 42; fi return 0; fi return 3;} pub fnc main():int{return pick(1);}"
  }){
    const auto r=evaluate_source(source);
    if(!r.ok()||r.value!=42)return 1;
  }
  const auto reached=evaluate_source("pub fnc main():int {if 1 == 0 then return 42; fi return Integer.div_trunc(1,0);}");
  if(reached.error!=EvalError::divide_by_zero)return 1;
  // On-demand evaluation agrees with eager evaluation on every operator.
  for(const auto* e:{"a % b","a & b","a | b","a ^^ b","~a","b <<< 2","a ashr 1","a >>> 60",
      "a % 0","b <<< 64","a ashr -1","a >>> 64"}){
    const std::string head="pub fnc main(): int { val int a = -7; val int b = 3; return ";
    const auto eager=evaluate_source(head+e+"; }");
    const auto lazy=evaluate_source(head+"true ? ("+e+") : 1; }");
    const auto untaken=evaluate_source(head+"true ? 42 : ("+e+"); }");
    if(eager.error==EvalError::parse_error||eager.error==EvalError::invalid_ast)return 1;
    if(lazy.error!=eager.error||lazy.value!=eager.value)return 1;
    if(!untaken.ok()||untaken.value!=42)return 1;
  }
  // Explicit sequence syntax, ordinary calls, prefix fault ordering.
  for(const auto* e:{"seq! (1,2,42)","(> 3,4,42)","seq! (42)",
      "seq! (1,seq! (2,42))","seq! (1,2)+40","(> 3,(> 4,5),42)",
      "seq 1,(> 2,3),42","seq! 1,2,42"}){
    const auto value=evaluate_source(program(e));
    if(!value.ok()||value.value!=42)return 1;
  }
  if(evaluate_source(program("seq! (Integer.div_trunc(1,0),9223372036854775807+1,42)")).error!=EvalError::divide_by_zero)return 1;
  if(evaluate_source(program("(> 9223372036854775807+1,Integer.div_trunc(1,0),42)")).error!=EvalError::overflow)return 1;
  for(const auto* call:{"seq(4,2)","seq (4,2)","seq! (seq(4,2),42)"}){
    const auto value=evaluate_source(std::string("fnc seq(int a,int b):int{return a*10+b;} fnc main():int{return ")+call+";}");
    if(!value.ok()||value.value!=42)return 1;
  }

  // Explicit task-local rebinding: checked independently of NDEBUG.
  for(const auto* body:{"let int x=1;set x<-42;return x;",
      "let int x=20;val int old=x;set x<-22;return old+x;",
      "let int x=40;set x <- sync task {let int y=x;set y <- y+1;return y;};return x+1;"}){
    const auto result=evaluate_source(program(std::string("sync task {")+body+"}"));
    if(!result.ok()||result.value!=42)return 1;
  }
  for(const auto* body:{"let int x=1;x=42;return x;",
      "val int x=1;set x<-42;return x;",
      "let int x=1;return sync task {set x <- 42;return x;};",
      "let int x=1;set! x=42;return x;","set x<-42;return x;"}){
    if(parse_source(program(std::string("sync task {")+body+"}")).ok())return 1;
  }
  if(evaluate_source(program("sync task {let int x=0;set x <- Integer.div_trunc(1,0);set x <- 9223372036854775807+1;return x;}")).error!=EvalError::divide_by_zero)return 1;
  if(evaluate_source(program("sync task {let int x=0;set x <- 9223372036854775807+1;set x <- 42;return x;}")).error!=EvalError::overflow)return 1;

  // Ordinary fixed locals execute through the checked scalar graph.
  for (const auto* declaration : {"int x=42;", "const x=42;",
      "const int x=42;", "const x:int=42;", "const x as int=42;",
      "val int x=42;", "val x as int=42;", "const mut int x=42;",
      "const mut x as int=42;"}) {
    const auto input=std::string("fnc main():int{")+declaration+"return x;}";
    const auto result=evaluate_source(input);
    assert(result.ok()&&result.value==42);
  }
  assert(evaluate_source("fnc main():int{val int y=40;const x as int=y+2;return x;}").value==42);
  // Redundant mut preserves val semantics, including the fixed root.
  for (const auto* decl : {"val mut int x=42;", "val int x=42;", "const mut int x=42;"}) {
    const auto input=std::string("fnc main():int{")+decl+"return x;}";
    const auto parsed=parse_source(input);
    assert(parsed.ok());
    if (input.find("val mut") != std::string::npos) {
      assert(parsed.redundant_mut_offsets.size()==1);
      assert(parsed.redundant_mut_offsets.front()==input.find("mut"));
    } else {
      assert(parsed.redundant_mut_offsets.empty());
    }
    const auto result=evaluate_source(input);
    assert(result.ok() && result.value==42);
  }
  for (const auto* invalid : {"const x as bool=42;", "const int x;",
      "const int x=1;const x as int=42;",
      "val mut int x=1;set x<-42;",
      "val mut mut int x=42;", "val mut int x=42;set x<-1;",
      "const mut int x=1;set x<-42;", "int x=1;set x<-42;"}) {
    const auto input=std::string("fnc main():int{")+invalid+"return x;}";
    assert(!parse_source(input).ok());
  }
  struct Case { const char* expr; i64 expected; };
  for (const auto c : {
    Case{"42",42}, {"4 + 5 * 6",34}, {"(4 + 5) * 6",54},
    {"10 - 2 * 3",4}, {"-10 + +3",-7}, {"Integer.div_trunc(-7, 3)",-2},
    {"-7 % 3",-1}, {"7 % -3",1}, {"-7 % -3",-1},
    // The signed remainder is representable even when the quotient is not.
    {"-9223372036854775808 % -1",0},
    {"-9223372036854775808",std::numeric_limits<i64>::min()},
    {"-0009223372036854775808",std::numeric_limits<i64>::min()},
    {"9223372036854775807",std::numeric_limits<i64>::max()},
    {"-9223372036854775808 + 1",std::numeric_limits<i64>::min() + 1},
    {"Integer.div_trunc(8,2)*3+1",13},
    {"1 <<< 63",std::numeric_limits<i64>::min()},
    {"-1 >>> 1",std::numeric_limits<i64>::max()},
    {"-8 ashr 2",-2}, {"(1 <<< 63) >>> 63",1},
    {"-8 ashr 2 + 1",-1}, {"~0",-1}, {"-1 & 42",42}, {"1 | 4",5}, {"6 ^^ 3",5},
    {"~0 & 255",255}, {"1 | 2 & 4",1}, {"1 ^^ 3 & 2",3},
    {"1 | 2 ^^ 3 & 2",1}, {"~(-9223372036854775808)",9223372036854775807LL}
  }) {
    const auto value = evaluate_source(program(c.expr));
    assert(value.ok() && *value.value == c.expected);
  }
  for (const char* expr : {
    "9223372036854775807 + 1",
    "-9223372036854775808 - 1",
    "-0009223372036854775808 - 1",
    "Integer.div_trunc(-9223372036854775808, -1)",
    "-(-9223372036854775808)",
    "9223372036854775807 * 2"
  }) assert(evaluate_source(program(expr)).error == EvalError::overflow);
  for (const char* expr : {"Integer.div_trunc(1, 0)", "2 % 0", "Integer.div_trunc(1, 7 - 7)"})
    assert(evaluate_source(program(expr)).error == EvalError::divide_by_zero);
  // '/' on two integers gives a double, so the i64 subset refuses it at the
  // slash instead of truncating; only Integer.div_trunc is whole-number.
  for (const char* expr : {"85 / 2", "84 / 2", "1 / 0", "1 + 7 / 3", "(1 + 7) / 3"}) {
    const auto source = program(expr);
    const auto parsed = parse_source(source);
    assert(!parsed.ok() && parsed.error == ParseError::int_division);
    assert(source[parsed.error_offset] == '/');
  }
  assert(!parse_source("fnc h(int x): int { return x / 2; } pub fnc main(): int { return 42; }").ok());
  assert(evaluate_source("pub fnc main(): int { return h(85); } fnc h(int x): int { return Integer.div_trunc(x, 2); }").value == 42);
  for (const char* expr : {"Integer.div_trunc(1)", "Integer.div_trunc(1, 2, 3)", "Integer.div_trunc()",
      "Integer.div_trunc", "Integer.div(1, 2)", "Integer(1, 2)"})
    assert(!parse_source(program(expr)).ok());
  for (const char* expr : {"1 <<< 64", "1 <<< -1", "1 >>> 64",
      "1 ashr -1", "1 <<< (32 + 32)"})
    assert(evaluate_source(program(expr)).error == EvalError::shift_distance);
  assert(evaluate_source("fnc main(): int { ^ 12 ^^ 10; }").value == 6);
  assert(evaluate_source(program("12 ^ 10")).error == EvalError::parse_error);
  assert(evaluate_source(program("abc")).error == EvalError::parse_error);
  auto ast = parse_source(program("5+3"));
  assert(ast.ok());
  ast.nodes[0].op = Op::add; ast.nodes[0].left = 0;
  assert(evaluate(ast).error == EvalError::invalid_ast);
  auto detached = parse_source(program("5+3"));
  assert(detached.ok() && validate_ast(detached));
  detached.root = 0;
  assert(!validate_ast(detached));
  assert(evaluate(detached).error == EvalError::invalid_ast);
  auto stray = parse_source(program("5+3"));
  stray.nodes.push_back(Node{Op::literal, 0, 0, 12});
  stray.root = stray.nodes.size()-1;
  assert(!validate_ast(stray));
  assert(evaluate(stray).error == EvalError::invalid_ast);
  auto forged = parse_source(program("5+3"));
  forged.nodes.back().op = static_cast<Op>(999);
  assert(!validate_ast(forged));
  assert(evaluate(forged).error == EvalError::invalid_ast);
  auto bad_unary = parse_source(program("~7"));
  assert(bad_unary.ok());
  bad_unary.nodes.back().right = 1;
  assert(!validate_ast(bad_unary));
  assert(evaluate(bad_unary).error == EvalError::invalid_ast);
  const auto range = parse_source("type R = int where self >= 1 and self <= 42; fnc main(): int { return 42::<R>; }");
  assert(range.ok() && evaluate(range).value == 42);
  assert(evaluate_source("type R = int where self > 0; fnc main(): int { return 0::<R>; }").error == EvalError::refinement_violation);
  const std::string contract_header="type R = int where self >= 1 and self <= 42; fnc f(int x) -> int requires x >= 1 requires x <= 42";
  const std::string contract_tail=" pub fnc main() -> int { return f(2); }";
  for(const char* body:{" { return Integer.div_trunc(84,x); }","\nbegin return Integer.div_trunc(84,x); end"," :: return Integer.div_trunc(84,x); end","\n:: return Integer.div_trunc(84,x); end"}){
    const auto parsed=parse_verified_strict_i64(contract_header+body+contract_tail);
    assert(parsed.ok()&&evaluate(parsed).value==42);
  }
  for(const char* body:{" begin return Integer.div_trunc(84,x); end"," :: return Integer.div_trunc(84,x); }"," :: return Integer.div_trunc(84,x);"," :: begin return Integer.div_trunc(84,x); end"})
    assert(!parse_verified_strict_i64(contract_header+body+contract_tail).ok());
  // Host-model controls only: native C++ guest execution is a separate gate.
  // NOT lowers only in the verified predicate lane. The true/false
  // fact swap must make the nonzero divisor proof available on the true edge.
  // Ordinary scalar Boolean slots and short-circuit conditional returns.
  for(const auto& source : {
      "pub fnc main(): int { if ¬false && !false then return 42; else return 0; fi }",
      "pub fnc main(): int { val bool b = ¬false; val bool c = b && !!true; if c then return 42; else return 0; fi }",
      "pub fnc main(): int { return (false || true && ¬false) ? 42 : 0; }"}) {
    const auto p=parse_source(source);assert(p.ok());assert(evaluate(p).value==42);
  }
  for(const auto& source : {
      "pub fnc main(): int { val bool b = true; return b + 1; }",
      "pub fnc main(): int { val bool b = true; return b; }",
      "pub fnc main(): int { if false && ¬1 then return 42; else return 0; fi }",
      "pub fnc main(): int { val bool b = true; if b¬ then return 42; else return 0; fi }"})assert(!parse_source(source).ok());
  assert(evaluate_source("fnc 合計(int Φ, int φ, int 数量, int 𠮷): int { return Φ + φ + 数量 + 𠮷; } pub fnc main(): int { return 合計(10,20,30,40); }").value==100);
  // An unused parameter still evaluates exactly once and traps before the result.
  assert(evaluate_source("fnc f(int x): int { return 42; } pub fnc main(): int { return f(Integer.div_trunc(1,0)); }").error==EvalError::divide_by_zero);
  assert(!parse_source("fnc f(int x): int { return f(x); } pub fnc main(): int { return f(1); }").ok());
  assert(!parse_source("fnc f(int x): int { return missing; } pub fnc main(): int { return 42; }").ok());
  assert(evaluate_source("fnc f(): int { val bool b = true; return b ? 42 : 0; } pub fnc main(): int { val x = 1; return f()+x; }").value==43);
  const std::string unicode_prefix = "type R = int where self >= 1 and self <= 42; ";
  for (const auto* body : {
      "fnc f(int x) -> int { if ¬(x == 0) { return Integer.div_trunc(42,x); } return 42; } pub fnc main() -> int { return f(1); }",
      "fnc f(int x) -> int { if ¬¬(x == 0) { return 42; } return 0; } pub fnc main() -> int { return f(0); }",
      "fnc f(int x) -> int { if ¬false && ¬(x != 0) { return 42; } return 0; } pub fnc main() -> int { return f(0); }"}) {
    const auto parsed = parse_verified_strict_i64(unicode_prefix + body);
    assert(parsed.ok() && validate_ast(parsed) && evaluate(parsed).value == 42);
  }
  for (const auto* body : {
      "fnc f(int x) -> int { if ¬x { return 42; } return 0; } pub fnc main() -> int { return f(1); }",
      "fnc f(int x) -> int { if ¬x == 0 { return 42; } return 0; } pub fnc main() -> int { return f(0); }",
      "fnc f(int x) -> int { if ¬(x == 0) { return 42; } return Integer.div_trunc(42,x); } pub fnc main() -> int { return f(1); }"})
    assert(!parse_verified_strict_i64(unicode_prefix + body).ok());
  const std::string guard = "type R = int where self >= 1 and self <= 42; "
      "fnc f(int x) -> int { if x != 0 && Integer.div_trunc(42, x) > 0 { return 1; } return 42; } "
      "pub fnc main() -> int { return f(0); }";
  auto lazy = parse_verified_strict_i64(guard);
  assert(lazy.ok() && evaluate(lazy).value == 42);
  // A branch-local call must not execute its argument on the skipped path.
  const std::string helper_prefix = "type R = int where self >= 1 and self <= 42; "
      "fnc good(int x) -> int { val y=x; return y; } ";
  for (const auto* body : {
      "fnc f(int x) -> int { if x != 0 && good(Integer.div_trunc(42,x))>0 { return 1; } return 42; } pub fnc main() -> int { return f(0); }",
      "fnc f(int x) -> int { if x == 0 || good(Integer.div_trunc(42,x))>0 { return 42; } return 0; } pub fnc main() -> int { return f(0); }",
      "fnc f(int x) -> int { if x != 0 { return good(Integer.div_trunc(42,x)); } return 0; } pub fnc main() -> int { return f(1); }",
      "fnc outer(int x) -> int { return good(x); } fnc f(int x) -> int { if x != 0 { return outer(Integer.div_trunc(42,x)); } return 0; } pub fnc main() -> int { return f(1); }"}) {
    const auto parsed = parse_verified_strict_i64(helper_prefix + body);
    assert(parsed.ok() && validate_ast(parsed) && evaluate(parsed).value == 42);
  }
  for (const auto* body : {
      "fnc f(int x) -> int { if x == 0 { return good(Integer.div_trunc(42,x)); } return 42; } pub fnc main() -> int { return f(1); }",
      "fnc f(int x, int y) -> int { if x != 0 { return good(Integer.div_trunc(42,y)); } return 42; } pub fnc main() -> int { return f(1,1); }"})
    assert(!parse_verified_strict_i64(helper_prefix + body).ok());
  auto forged_choice = lazy;
  for(auto& n:forged_choice.nodes)if(n.op==Op::choose){n.value=-1;break;}
  assert(!validate_ast(forged_choice) && evaluate(forged_choice).error==EvalError::invalid_ast);
  // Transfer state must come from a scheduled, already evaluated version.
  const auto transfer=parse_verified_strict_i64(
    "type Count = int where self >= 0 and self <= 42; "
    "pub fnc main() -> int { let Count x = 0; let Count y = 0; "
    "while x < 42 { set x <- x+1; set y <- x; if x==42 { break; } } return y; }");
  assert(transfer.ok() && validate_ast(transfer) && evaluate(transfer).value==42);
  const auto group=std::find_if(transfer.nodes.begin(),transfer.nodes.end(),
    [](const auto& n){return n.op==Op::loop_group&&!n.exits.empty();});
  assert(group!=transfer.nodes.end()&&group->states.size()==2&&group->effects.size()>=2);
  const auto gi=static_cast<std::size_t>(group-transfer.nodes.begin());
  for(int mutation=0;mutation<6;++mutation){
    auto bad=transfer;auto& g=bad.nodes[gi];auto& x=g.exits.front();
    switch(mutation){
      case 0:x.values[0]=g.states[1];break;
      case 1:x.values[0]=g.right;break;
      case 2:x.condition=g.right;break;
      case 3:std::swap(g.effects[0],g.effects[1]);break;
      case 4:g.effects[1]=g.effects[0];break;
      case 5:g.updates[0]=g.states[1];break;
    }
    assert(!validate_ast(bad)&&evaluate(bad).error==EvalError::invalid_ast);
  }
  auto bad_range=range;
  bad_range.nodes.back().value=43;bad_range.nodes.back().upper=42;
  assert(evaluate(bad_range).error==EvalError::invalid_ast);
}
