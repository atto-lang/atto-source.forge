#include "runtime/MachineSessionV1.hpp"
#include "compiler/source_input.hpp"
#include <atomic>
#include <iostream>
#include <thread>
using namespace oresforge::runtime;
static void require(bool ok) { if (!ok) throw std::logic_error("session check failed"); }
template<class F> void stale(F f) {
  try { f(); } catch (const std::runtime_error&) { return; }
  throw std::logic_error("expected stale authority");
}
int main(int argc,char** argv) {
  require(argc==2);
  const auto source=read_regular_source(argv[1],65536,"limit");
  const std::array<std::int64_t,3> args{17,42,99};
  Mailbox box(11),foreign(11);
  const auto ref=box.ref();
  for (int i=0; i<100; ++i) {
    MachineSessionV1 session(box,ref,source,args),other(box,ref,source,args);
    const auto grant=session.issue(),copy=grant;
    require(!other.advance(ref,grant,"Paid"));
    require(!session.advance(ref,grant,"Cancelled"));
    stale([&]{session.advance(foreign.ref(),grant,"Paid");});
    session.revoke(grant);
    require(!session.advance(ref,copy,"Paid"));
    const auto a=session.issue(),b=session.issue();
    std::atomic<int> wins{0};
    auto compete=[&](auto token){if(session.advance(ref,token,"Paid")) ++wins;};
    std::thread left(compete,a),right(compete,b);
    left.join(); right.join();
    require(wins==1 && !session.result());
    require(!session.advance(ref,a,"Shipped") && !session.advance(ref,b,"Shipped"));
    const auto ship=session.issue();
    require(session.advance(ref,ship,"Shipped") && session.result()==42);
    require(!session.advance(ref,ship,"Shipped"));
    bool terminal=false;
    try { (void)session.issue(); } catch(const std::logic_error&) { terminal=true; }
    require(terminal);
  }
  MachineSessionV1 old(box,ref,source,args);
  const auto token=old.issue();
  const auto fresh=box.restart();
  stale([&]{old.advance(fresh,token,"Paid");});
  MachineSessionV1 next(box,fresh,source,args);
  require(!next.advance(fresh,token,"Paid"));
  box.close();
  stale([&]{(void)next.issue();});
  std::cout<<"100 competing grant pairs and lifecycle controls passed\n";
}
