#include "jit/tiered.hpp"
#include <cstdlib>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string_view>
using namespace oresforge;
using namespace oresforge::jit;
static void check(bool ok) { if (!ok) std::abort(); }
static Program binary(Op op, std::int64_t a, std::int64_t b) {
  return {{{Op::Constant,a},{Op::Constant,b},{op,0,0,1},{Op::Return,0,2}}};
}
int main() {
  const auto a=binary(Op::Add,40,2), b=binary(Op::Mul,6,7);
  const auto overflow=binary(Op::Add,std::numeric_limits<std::int64_t>::max(),1);
  const auto divzero=binary(Op::Div,1,0);
  constexpr unsigned actions=5, depth=6, histories=15625;
  for (unsigned history=0;history<histories;++history) {
    Executor e({2,3});
    unsigned encoded=history, previous=actions, count=0, total=0;
    for (unsigned step=0;step<depth;++step) {
      const unsigned action=encoded%actions; encoded/=actions;
      if (action<2) {
        check(e.run(action==0?a:b)==42);
        count=previous==action?count+1:1; previous=action; ++total;
      } else if (action==2 || action==3) {
        bool threw=false;
        try { (void)e.run(action==2?overflow:divzero); }
        catch (const std::runtime_error& error) {
          threw=true;
          check(std::string_view(error.what())==(action==2?"i64 add overflow":"division by zero"));
        }
        check(threw);
      } else { e.reset_profile(); previous=actions; count=0; }
      const auto expected=count>=3?Tier::OptimizedRequested:count>=2?Tier::BaselineRequested:Tier::Interpreter;
      check(e.profile_call_count()==count && e.call_count()==total);
      check(e.requested_tier()==expected && e.effective_tier()==Tier::Interpreter);
    }
  }
  Executor e({2,3});
  auto mutable_ir=a;
  check(e.run(mutable_ir)==42);
  mutable_ir.instructions[0].value=41;
  check(e.run(mutable_ir)==43 && e.profile_call_count()==1);
  check(e.run(mutable_ir)==43 && e.profile_call_count()==2);
  e.reset_profile();
  check(e.run(mutable_ir)==43 && e.profile_call_count()==1 && e.call_count()==4);
  std::cout<<"TIER_PROFILE_HOST_PASS histories="<<histories<<" transitions="<<histories*depth<<'\n';
}
