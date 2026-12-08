#pragma once
// Restricted, closed typed i64 recursion IR, including closed scalar upstreams.
// Emit a native state machine with explicit activations, no C++ recursion.
#include "atto/checked_i64.hpp"
#include <array>
#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace atto::forge::recursive {
enum class Op { literal, arg, self, neg, add, sub, mul, div, local };
struct Node {
  Op op;
  std::size_t left=0, right=0;
  i64 value=0;
};
struct Arm { std::optional<i64> key; std::size_t body; };
struct Stage {
  std::vector<Node> nodes;
  std::size_t subject=0;
  std::vector<Arm> arms;
};
inline constexpr std::size_t max_nodes=512, max_depth=64, max_edges=1024, max_bindings=16;
[[nodiscard]] inline bool validate(const Stage& p,std::size_t local_count=0) {
  if(local_count>max_bindings)return false;
  if(p.nodes.empty()||p.nodes.size()>max_nodes||p.subject>=p.nodes.size()||
     p.arms.empty()||p.arms.size()>64)return false;
  std::vector<std::size_t> depth(p.nodes.size(),1);
  for(std::size_t i=0;i<p.nodes.size();++i){
    const auto& n=p.nodes[i];
    switch(n.op){
      case Op::literal:if(n.left||n.right)return false;break;
      case Op::arg:if(n.left||n.right||n.value)return false;break;
      case Op::local:if(n.left>=local_count||n.right||n.value)return false;break;
      case Op::self:case Op::neg:
        if(n.left>=i||n.right||n.value)return false;
        depth[i]=1+depth[n.left];break;
      case Op::add:case Op::sub:case Op::mul:case Op::div:
        if(n.left>=i||n.right>=i||n.value)return false;
        depth[i]=1+(depth[n.left]>depth[n.right]?depth[n.left]:depth[n.right]);break;
      default:return false;
    }
    if(depth[i]>max_depth)return false;
  }
  std::set<i64> keys;
  for(std::size_t i=0;i<p.arms.size();++i){
    const auto& a=p.arms[i];
    if(a.body>=p.nodes.size())return false;
    if(a.key){if(!keys.insert(*a.key).second)return false;}
    else if(i+1!=p.arms.size())return false;
  }
  if(p.arms.back().key)return false;
  return true;
}
inline constexpr std::size_t max_stages=16;
// One finite allowance for an entire emitted standalone program, not per stage.
inline constexpr std::size_t max_program_fuel=100000000;
[[nodiscard]] inline std::string number(i64 n){
  return n==std::numeric_limits<i64>::min()?std::string("(-9223372036854775807LL-1LL)"):std::to_string(n)+"LL";
}
// The emitted workspace is borrowed by one evaluation, never grown or retained.
// Each activation has at most max_depth expression frames plus its root.
inline constexpr std::size_t standalone_workspace_frames=(max_edges+1)*(max_depth+1);
[[nodiscard]] inline std::size_t workspace_frames(const Stage& p,std::size_t local_count=0){
  if(!validate(p,local_count))return 0;
  std::array<std::size_t,max_nodes> depth{};
  std::size_t maximum=1;
  bool recursive=false;
  for(std::size_t i=0;i<p.nodes.size();++i){
    const auto& n=p.nodes[i];
    depth[i]=1;
    switch(n.op){
      case Op::self:recursive=true;[[fallthrough]];
      case Op::neg:depth[i]=1+depth[n.left];break;
      case Op::add:case Op::sub:case Op::mul:case Op::div:
        depth[i]=1+(depth[n.left]>depth[n.right]?depth[n.left]:depth[n.right]);break;
      default:break;
    }
    if(depth[i]>maximum)maximum=depth[i];
  }
  return (maximum+1)*(recursive?max_edges+1:1);
}
[[nodiscard]] inline std::string preamble(){
  return R"(#include "atto/checked_i64.hpp"
#include <cstdio>
#include <cstdlib>
#include <span>
using atto::forge::i64;
struct Frame { std::size_t id,depth; i64 arg; unsigned phase=0; i64 left=0; };
[[noreturn]] static void fail(const char* text,int code){std::fputs(text,stderr);std::exit(code);}
)";
}
[[nodiscard]] inline std::optional<std::string> emit_function(const Stage& p,std::size_t function_id,std::size_t local_count=0,bool metered=false){
  if(!validate(p,local_count)||function_id>max_stages+max_bindings)return std::nullopt;
  auto idx=[](std::size_t n){return std::to_string(n);};
  std::string out="static i64 evaluate"+idx(function_id)+"(i64 input,std::span<Frame> frames"+(local_count?", [[maybe_unused]] std::span<const i64> locals":"")+(metered?", std::size_t& fuel":"")+"){\n";
  if(local_count)out+="  if(locals.size()!="+idx(local_count)+")fail(\"E_IR\\n\",76);\n";
  out+=R"(  std::size_t used=0;
  i64 result=0;
  auto push=[&](std::size_t id,i64 arg,std::size_t depth){
    if(used>=frames.size())fail("E_STACK\n",75);
    frames[used++]={id,depth,arg};
  };
  auto finish=[&](i64 v){result=v;--used;};
  [[maybe_unused]] auto checked=[](std::optional<i64> v){if(!v)fail("E_OVERFLOW\n",70);return *v;};
)";
  const auto root=idx(p.nodes.size());
  out+="  push("+root+",input,0);\n  while(used!=0){\n";
  if(metered)out+="    if(fuel==0){fail(\"E_FUEL\\n\",77);}\n    --fuel;\n";
  out+="    auto f=frames[used-1];\n    switch(f.id){\n";
  const auto child=[&](std::size_t n){return "push("+idx(n)+",f.arg,f.depth);";};
  for(std::size_t i=0;i<p.nodes.size();++i){
    const auto& n=p.nodes[i];
    out+="      case "+idx(i)+": { ";
    if(n.op==Op::literal)out+="finish("+number(n.value)+");";
    else if(n.op==Op::arg)out+="finish(f.arg);";
    else if(n.op==Op::local)out+="finish(locals["+idx(n.left)+"]);";
    else {
      out+="if(f.phase==0){frames[used-1].phase=1;"+child(n.left)+"} ";
      if(n.op==Op::neg)out+="else finish(checked(atto::forge::checked_neg(result)));";
      else if(n.op==Op::self)
        out+="else if(f.phase==1){if(f.depth>=1024)fail(\"E_STACK\\n\",75);frames[used-1].phase=2;push("+root+",result,f.depth+1);}else finish(result);";
      else{
        out+="else if(f.phase==1){frames[used-1].left=result;frames[used-1].phase=2;"+child(n.right)+"}else{";
        const char* name=n.op==Op::add?"add":n.op==Op::sub?"sub":n.op==Op::mul?"mul":"div";
        if(n.op==Op::div)out+="if(result==0)fail(\"E_DIVZERO\\n\",71);";
        out+="finish(checked(atto::forge::checked_"+std::string(name)+"(f.left,result)));}";
      }
    }
    out+=" break; }\n";
  }
  out+="      case "+root+": { if(f.phase==0){frames[used-1].phase=1;"+child(p.subject)+"}else if(f.phase==1){frames[used-1].phase=2;switch(result){";
  for(const auto& a:p.arms){
    out+=(a.key?"case "+number(*a.key)+":":"default:")+child(a.body)+"break;";
  }
  out+="}}else finish(result);break;}\n      default:fail(\"E_IR\\n\",76);\n    }\n  }\n  return result;\n}\n";
  if(out.size()>256*1024)return std::nullopt;
  return out;
}
[[nodiscard]] inline std::optional<std::string> emit(const Stage& p,i64 input,std::size_t fuel_limit=max_program_fuel){
  if(fuel_limit==0||fuel_limit>max_program_fuel)return {};
  auto fn=emit_function(p,0,0,true);if(!fn)return {};
  auto out=preamble()+*fn;
  out+="int main(){static Frame workspace["+std::to_string(workspace_frames(p))+"]{};std::size_t fuel="+std::to_string(fuel_limit)+";std::printf(\"%lld\\n\",static_cast<long long>(evaluate0("+number(input)+",workspace,fuel)));}\n";
  if(out.size()>256*1024)return {};
  return out;
}
// Binding initializers and upstream are closed, with backward local-slot
// references only. Eagerly execute each initializer even if unused.
[[nodiscard]] inline bool validate_prefix(const Stage& p,std::size_t local_count){
  if(!validate(p,local_count)||p.arms.size()!=1||p.arms.front().key)return false;
  for(const auto& n:p.nodes)if(n.op==Op::arg||n.op==Op::self)return false;
  return true;
}
[[nodiscard]] inline std::optional<std::string> emit_pipeline(const Stage& upstream,const std::vector<Stage>& stages,const std::vector<Stage>& bindings={},std::size_t fuel_limit=max_program_fuel){
  if(fuel_limit==0||fuel_limit>max_program_fuel)return {};
  if(stages.empty()||stages.size()>max_stages||bindings.size()>max_bindings||
     !validate_prefix(upstream,bindings.size()))return {};
  auto out=preamble();
  std::size_t capacity=workspace_frames(upstream,bindings.size());
  for(const auto& stage:stages){
    const auto needed=workspace_frames(stage);
    if(!needed)return {};
    if(needed>capacity)capacity=needed;
  }
  for(std::size_t i=0;i<bindings.size();++i){
    if(!validate_prefix(bindings[i],i))return {};
    const auto needed=workspace_frames(bindings[i],i);
    if(needed>capacity)capacity=needed;
  }
  std::string main="int main(){static Frame workspace["+std::to_string(capacity)+"]{};std::size_t fuel="+std::to_string(fuel_limit)+";";
  if(!bindings.empty())main+="i64 locals["+std::to_string(bindings.size())+"]{};";
  for(std::size_t i=0;i<bindings.size();++i){
    if(!validate_prefix(bindings[i],i))return {};
    auto fn=emit_function(bindings[i],i,i,true);if(!fn)return {};
    out+=*fn;
    if(out.size()>256*1024)return {};
    main+="locals["+std::to_string(i)+"]=evaluate"+std::to_string(i)+"(0,workspace"+(i?",{locals,"+std::to_string(i)+"}":"")+",fuel);";
  }
  const auto base=bindings.size();
  auto first=emit_function(upstream,base,base,true);if(!first)return {};
  out+=*first;
  main+="auto value=evaluate"+std::to_string(base)+"(0,workspace"+(base?",{locals,"+std::to_string(base)+"}":"")+",fuel);";
  for(std::size_t i=0;i<stages.size();++i){
    auto fn=emit_function(stages[i],base+i+1,0,true);if(!fn)return {};
    out+=*fn;
    if(out.size()>256*1024)return {};
    main+="value=evaluate"+std::to_string(base+i+1)+"(value,workspace,fuel);";
  }
  out+=main+"std::printf(\"%lld\\n\",static_cast<long long>(value));}\n";
  if(out.size()>256*1024)return {};
  return out;
}
} // namespace atto::forge::recursive
