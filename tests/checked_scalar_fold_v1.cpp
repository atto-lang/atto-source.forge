#include "compiler/checked_scalar_fold.hpp"
#include <array>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string>
using namespace oresforge;
using I=std::int64_t;
struct Outcome {
  bool ok; I value; std::string error;
  bool operator==(const Outcome&) const=default;
};
static Outcome run(const Program& p,std::span<const I> args={}) {
  try {return {true,interpret(p,args),{}};}
  catch(const std::runtime_error& e){return {false,0,e.what()};}
}
static void check(bool b){if(!b)std::abort();}
int main(){
  constexpr I lo=std::numeric_limits<I>::min(),hi=std::numeric_limits<I>::max();
  const std::array<I,9> points{lo,lo+1,-2,-1,0,1,2,hi-1,hi};
  const std::array<Op,4> ops{Op::Add,Op::Sub,Op::Mul,Op::Div};
  unsigned cases=0,folded=0,errors=0;
  for(auto op:ops) for(I a:points) for(I b:points){
    Program p{{{Op::Constant,a},{Op::Constant,b},{op,0,0,1},{Op::Return,0,2}}};
    auto q=fold_checked_scalar(p);
    const auto result=run(p);
    check(result==run(q));
    check(q==fold_checked_scalar(q));
    check(q.instructions.size()==p.instructions.size());
    if(result.ok){check(q.instructions[2].op==Op::Constant);++folded;}
    else{check(q.instructions[2]==p.instructions[2]);++errors;}
    // The first failure must survive even if its result is unused.
    for(auto op2:ops) for(I c:points){
      Program chain{{{Op::Constant,a},{Op::Constant,b},{op,0,0,1},
        {Op::Constant,c},{op2,0,2,3},{Op::Return,0,4}}};
      check(run(chain)==run(fold_checked_scalar(chain)));
      Program dead=chain;dead.instructions.back().a=3;
      check(run(dead)==run(fold_checked_scalar(dead)));
      cases+=2;
    }
    Program dynamic{{{Op::Parameter,0},{Op::Constant,b},{op,0,0,1},{Op::Return,0,2}},1};
    check(dynamic==fold_checked_scalar(dynamic));
    check(run(dynamic,std::span<const I>(&a,1))==run(fold_checked_scalar(dynamic),std::span<const I>(&a,1)));
    ++cases;
  }
  check(folded==240&&errors==84&&cases==23652);
  std::cout<<"CHECKED_FOLD_PASS comparisons="<<cases<<" folded="<<folded<<" errors="<<errors<<'\n';
}
