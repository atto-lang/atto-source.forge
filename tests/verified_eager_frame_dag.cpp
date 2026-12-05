// Independent concrete last-use and value replay against the production planner.
#include "atto/verified_scalar_frame.hpp"
#include <cstdlib>
#include <iostream>
#include <functional>
using namespace atto::forge::scalar;
using atto::forge::i64;
static void require(bool b){if(!b)std::abort();}
int main(){
 unsigned accepted=0,rejected=0,reused=0,checks=0;
 Parsed p;
 auto run=[&](){
  p.root=p.nodes.size()-1;
  const auto plan=verified_eager_frame(p);
  if(!validate_ast(p)){require(!plan);++rejected;return;}
  require(bool(plan));++accepted;
  const auto n=p.nodes.size();
  require(plan->slots.size()==n&&plan->count>0&&plan->count<=n);
  if(plan->count<n)++reused;
  // For every evaluation boundary, reconstruct future references by scanning
  // the graph independently; no producer's last-use or certificate is trusted.
  std::vector<i64> logical(n),physical(plan->count);
  std::vector<std::size_t> owner(plan->count,n);
  auto operands=[&](std::size_t i){
    const auto& x=p.nodes[i];
    if(x.op==Op::literal)return std::vector<std::size_t>{};
    if(x.op==Op::copy||x.op==Op::neg)return std::vector<std::size_t>{x.left};
    return std::vector<std::size_t>{x.left,x.right};
  };
  for(std::size_t i=0;i<n;++i){
    const auto& x=p.nodes[i];const auto args=operands(i);
    for(auto j:args){
      require(plan->slots[j]<plan->count&&owner[plan->slots[j]]==j);
      require(physical[plan->slots[j]]==logical[j]);++checks;
    }
    auto val=[&](std::size_t j){return logical[j];};
    switch(x.op){
      case Op::literal:logical[i]=x.value;break;
      case Op::copy:logical[i]=val(x.left);break;
      case Op::sequence:logical[i]=val(x.right);break;
      case Op::neg:logical[i]=-val(x.left);break;
      case Op::add:logical[i]=val(x.left)+val(x.right);break;
      case Op::sub:logical[i]=val(x.left)-val(x.right);break;
      case Op::mul:logical[i]=val(x.left)*val(x.right);break;
      default:std::abort();
    }
    const auto slot=plan->slots[i];require(slot<plan->count);
    for(std::size_t j=0;j<i;++j){
      bool live=false;
      for(std::size_t k=i+1;k<n;++k)for(auto ref:operands(k))if(ref==j)live=true;
      if(live)require(plan->slots[j]!=slot&&owner[plan->slots[j]]==j);
    }
    owner[slot]=i;physical[slot]=logical[i];
  }
  require(owner[plan->slots[p.root]]==p.root&&physical[plan->slots[p.root]]==logical[p.root]);
  // Each accepted generated expression must also be representable.
  require(bool(emit_verified_frame(p)));
 };
 // All postorder DAGs with up to four nodes, using bounded literals and
 // single/binary operations. Values are small enough for exact i64 replay.
 std::function<void(unsigned)> enumerate=[&](unsigned target){
  const auto i=p.nodes.size();
  if(i==target){run();return;}
  auto push=[&](Node x){p.nodes.push_back(x);enumerate(target);p.nodes.pop_back();};
  for(i64 v:{-2,0,2})push(Node{Op::literal,0,0,v});
  for(std::size_t j=0;j<i;++j){
   push(Node{Op::copy,j,0,0});push(Node{Op::neg,j,0,0});
   for(std::size_t k=0;k<i;++k)for(auto op:{Op::add,Op::sub,Op::mul,Op::sequence})push(Node{op,j,k,0});
  }
 };
 for(unsigned n=1;n<=4;++n)enumerate(n);
 require(accepted>0&&rejected>0&&reused>0&&checks>0);
 // Unknown, forward/self and non-scalar shapes must refuse.
 p.nodes={Node{Op::literal,0,0,42},Node{Op::copy,1,0,0}};p.root=1;require(!verified_eager_frame(p));
 p.nodes={Node{Op::literal,0,0,42},Node{Op::div,0,0,0}};require(!verified_eager_frame(p));
 p.nodes={Node{Op::literal,0,0,42}};p.root=0;p.trace_steps={std::string("scope")};require(!verified_eager_frame(p));
 std::cout<<"FORGE_DAG_REPLAY_PASS accepted="<<accepted<<" rejected="<<rejected<<" reused="<<reused<<" reads="<<checks<<" controls=3\n";
}
