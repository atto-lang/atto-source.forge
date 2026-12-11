#include "runtime/ActorCheckedFrameBudget.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
using namespace oresforge::runtime;
static void check(bool good) { if (!good) std::abort(); }
template<class F> static void deny(F f) {
  try { f(); } catch (const std::exception&) { return; }
  std::abort();
}
int main() {
  MonotonicDomainV1 issuer(UINT64_MAX - 2);
  check(issuer.try_issue() == UINT64_MAX - 1);
  for (int i=0;i<1000;++i) check(issuer.try_issue() == 0);
  ActorCheckedFrameBudget fatal(64, 2), other(64, 2);
  auto first=fatal.enter_frame(24), second=fatal.enter_frame(32);
  auto foreign=other.enter_frame(8);
  deny([&]{fatal.leave_frame(first);});
  deny([&]{fatal.leave_frame(foreign);});
  check(fatal.active_frames()==2 && fatal.used_bytes()==56);
  try { fatal.enter_frame(1); std::abort(); }
  catch(const ActorCheckedFrameBudget::Overflow& e) {check(e.limit()==ActorFrameOverflowLimit::FrameCount);}
  fatal.leave_frame(second); fatal.leave_frame(first);
  check(fatal.used_bytes()==0 && fatal.active_frames()==0);
  deny([&]{fatal.enter_frame(1);});
  check(fatal.terminal_overflow()==ActorFrameOverflowLimit::FrameCount);
  other.leave_frame(foreign);
  for(int i=0;i<10000;++i) {
    auto t=other.enter_frame(64);
    deny([&]{other.leave_frame(foreign);});
    other.leave_frame(t);
    foreign=t;
  }
  ActorCheckedFrameBudget bytes(SIZE_MAX, 4);
  auto all=bytes.enter_frame(SIZE_MAX);
  try {bytes.enter_frame(1); std::abort();}
  catch(const ActorCheckedFrameBudget::Overflow& e) {check(e.limit()==ActorFrameOverflowLimit::ByteCapacity);}
  bytes.leave_frame(all);
  check(bytes.used_bytes()==0 && bytes.terminal_overflow()==ActorFrameOverflowLimit::ByteCapacity);
  alignas(ActorCheckedFrameBudget) unsigned char storage[sizeof(ActorCheckedFrameBudget)];
  auto* old=new(storage) ActorCheckedFrameBudget(64,2);
  auto stale=old->enter_frame(8); old->leave_frame(stale); old->~ActorCheckedFrameBudget();
  auto* fresh=new(storage) ActorCheckedFrameBudget(64,2);
  auto live=fresh->enter_frame(8); deny([&]{fresh->leave_frame(stale);});
  fresh->leave_frame(live); fresh->~ActorCheckedFrameBudget();
  std::cout << "FORGE_CHECKED_FRAME_HOST_PASS reuse=10000 exhausted_issuer=1000\n";
}
