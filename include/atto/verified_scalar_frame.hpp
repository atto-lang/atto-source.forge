#pragma once
// Opt-in scalar postorder frame emitter. Shared checker pinned to common-source
// 130caae26ffe30ec7897e2360e0524b47aa6c441. No pointer/owned/async admission.
#include "atto/scalar_emit.hpp"
#include "atto/closure_frame_pair_certificate.hpp"
namespace atto::forge::scalar {
namespace frame = atto::closure_frame;
struct EagerFramePlan { std::vector<std::size_t> slots; std::size_t count=0; };
inline std::optional<EagerFramePlan> verified_eager_frame(const Parsed& p) {
  if(!validate_ast(p)||p.nodes.size()>32||p.local||p.reusable_slot||
     p.point_placement||p.flat_placement||!p.trace_steps.empty())return std::nullopt;
  const auto n=p.nodes.size();
  std::vector<std::vector<std::size_t>> reads(n);
  std::vector<std::size_t> last(n);
  for(std::size_t i=0;i<n;++i){
    last[i]=i;
    const auto& x=p.nodes[i];
    switch(x.op){
      case Op::literal:break;
      case Op::copy:case Op::neg:reads[i]={x.left};break;
      case Op::sequence:case Op::add:case Op::sub:case Op::mul:reads[i]={x.left,x.right};break;
      default:return std::nullopt;
    }
    for(auto j:reads[i]){if(j>=i)return std::nullopt;last[j]=i;}
  }
  last[p.root]=n;
  EagerFramePlan plan;plan.slots.resize(n);
  std::vector<bool> used(n,false);
  std::vector<frame::Cell> cells(n);
  struct Event { frame::Op op; std::uint32_t cell; };
  std::vector<Event> events;
  const auto event=[&](frame::Op op,std::size_t i){events.push_back({op,static_cast<std::uint32_t>(i)});};
  for(std::size_t i=0;i<n;++i){
    for(auto j:reads[i])event(frame::Op::use,j);
    // Compute the result into a temporary before reusing any operand slot.
    for(std::size_t j=0;j<i;++j)if(last[j]==i){event(frame::Op::drop,j);used[plan.slots[j]]=false;}
    const auto found=std::find(used.begin(),used.end(),false);
    if(found==used.end())return std::nullopt;
    const auto slot=static_cast<std::size_t>(found-used.begin());used[slot]=true;
    plan.slots[i]=slot;plan.count=std::max(plan.count,slot+1);
    cells[i]={static_cast<std::uint64_t>(slot)*8,8,8};
    event(frame::Op::begin,i);
    if(last[i]==i){event(frame::Op::drop,i);used[slot]=false;}
  }
  event(frame::Op::use,p.root);event(frame::Op::drop,p.root);event(frame::Op::exit,0);
  if(events.size()>128)return std::nullopt;
  std::vector<std::uint32_t> successors(events.size());
  std::vector<frame::Node> nodes;nodes.reserve(events.size());
  for(std::size_t i=0;i<events.size();++i){
    successors[i]=static_cast<std::uint32_t>(i+1);
    nodes.push_back({events[i].op,events[i].cell,i+1<events.size()?std::span<const std::uint32_t>(&successors[i],1):std::span<const std::uint32_t>()});
  }
  std::vector<std::vector<std::uint8_t>> cert(n*(n+1)/2,std::vector<std::uint8_t>(nodes.size()));
  std::vector<bool> live(n,false);
  for(std::size_t u=0;u<nodes.size();++u){
    std::size_t k=0;
    for(std::size_t i=0;i<n;++i)for(std::size_t j=i;j<n;++j){
      const unsigned m=(live[i]?1u:0u)|(j!=i&&live[j]?2u:0u);
      cert[k++][u]=static_cast<std::uint8_t>(1u<<m);
    }
    const auto e=events[u];
    if(e.op==frame::Op::begin)live[e.cell]=true;
    if(e.op==frame::Op::drop)live[e.cell]=false;
  }
  std::vector<std::span<const std::uint8_t>> spans;
  for(const auto& mask:cert)spans.emplace_back(mask);
  if(!frame::verify({static_cast<std::uint64_t>(plan.count)*8,8,cells,nodes},spans))return std::nullopt;
  return plan;
}
inline std::optional<std::string> emit_verified_frame(const Parsed& p){
  auto plan=verified_eager_frame(p);if(!plan)return std::nullopt;
  std::string out="#include <atto/checked_i64.hpp>\n#include <cstdio>\n#include <limits>\nint main(){\n";
  out+="  static_assert(sizeof(atto::forge::i64)==8);\n  alignas(8) atto::forge::i64 frame["+std::to_string(plan->count)+"]{};\n";
  auto slot=[&](std::size_t i){return "frame["+std::to_string(plan->slots[i])+"]";};
  for(std::size_t i=0;i<p.nodes.size();++i){
    const auto& x=p.nodes[i];std::string expr,op;
    switch(x.op){
      case Op::literal:expr=x.value==std::numeric_limits<i64>::min()?"std::numeric_limits<atto::forge::i64>::min()":std::to_string(x.value);break;
      case Op::copy:expr=slot(x.left);break;
      case Op::sequence:expr=slot(x.right);break;
      case Op::neg:op="checked_neg("+slot(x.left)+")";break;
      case Op::add:case Op::sub:case Op::mul:
        op=std::string(x.op==Op::add?"checked_add":x.op==Op::sub?"checked_sub":"checked_mul")+"("+slot(x.left)+","+slot(x.right)+")";break;
      default:return std::nullopt;
    }
    // Separate full expressions guarantee all operand reads precede storage overwrite.
    out+="  { ";
    if(!op.empty())out+="auto tmp=atto::forge::"+op+"; if(!tmp){std::fputs(\"E_OVERFLOW\\n\",stderr);return 70;} "+slot(i)+"=*tmp; }\n";
    else out+="const atto::forge::i64 tmp="+expr+"; "+slot(i)+"=tmp; }\n";
  }
  out+="  std::printf(\"%lld\\n\",static_cast<long long>("+slot(p.root)+"));\n  return 0;\n}\n";
  if(out.size()>max_emitted_bytes)return std::nullopt;
  return out;
}
} // namespace atto::forge::scalar
