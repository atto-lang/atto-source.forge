#include "compiler/trap_option_status.hpp"
#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#ifdef ATTO_FORGE_PRODUCTION_TYPES
#include "compiler/call_native.hpp"
using oresforge::calls::Kind;
#else
// Stand-in matching the current checked callable opcode inventory; local
// standalone execution is not a compilation of the full Forge frontend.
enum class Kind {
  Constant, Parameter, Add, Sub, Mul, Less, LessEqual, Greater,
  GreaterEqual, Equal, NotEqual, If, Call, Boolean, Not, Ternary, And, Or, BooleanXor, Div, Trap, ResultCall, BindResult, Local, Ok, Some, None, OptionIf, OptionCall, BoolCall, IntegerXor, OptionMatch, OptionPayload, ResultMatch, ResultPayload, BoolIf, IntegerAnd, BoolParameter, ConditionalReturn, BoolConditionalReturn, Remainder, BindInt, IntLocal, Modulus
};
#endif
using namespace oresforge::calls;
static unsigned count=0;
static void check(bool condition) {
  if(!condition) { std::cerr<<"failed assertion "<<count<<'\n'; std::abort(); }
  ++count;
}
int main() {
  constexpr std::array allowed{Kind::Constant,Kind::Parameter,Kind::BoolParameter,
    Kind::Boolean,Kind::Not,Kind::And,Kind::Or,Kind::BooleanXor,
    Kind::Add,Kind::Sub,Kind::Mul,Kind::Div,Kind::Remainder,Kind::Modulus,
    Kind::IntegerXor,Kind::IntegerAnd,Kind::Less,Kind::LessEqual,Kind::Greater,
    Kind::GreaterEqual,Kind::Equal,Kind::NotEqual,Kind::If,Kind::Ternary,
    Kind::Some,Kind::None,Kind::OptionIf};
  for(int i=0;i<256;++i) {
    const auto k=static_cast<Kind>(i);
    check(closed_trap_status_kind(k)==(std::find(allowed.begin(),allowed.end(),k)!=allowed.end()));
  }
  unsigned mappings=0;
  for(int s=0;s<64;++s)for(int y=0;y<64;++y)for(int n=0;n<64;++n) {
    if(s==y||s==n||y==n)continue;
    for(bool ok:{false,true}) {
      const auto children=trap_status_match_children(s,y,n,ok);
      check(children[0]==s);
      for(bool present:{false,true})
        check(children[present?1u:2u]==((present==ok)?y:n));
      ++mappings;
    }
  }
  std::cout<<"assertions="<<count<<" distinct-mappings="<<mappings<<" failures=0\n";
}
