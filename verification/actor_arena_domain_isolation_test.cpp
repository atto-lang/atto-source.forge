#include "runtime/actor_arena.hpp"
#include <array>
#include <cstdio>
#include <stdexcept>
using oresforge::runtime::ActorArena;
static void check(bool ok) { if (!ok) throw std::runtime_error("arena domain invariant"); }
template<class F> static void denied(F f) {
  bool rejected=false;
  try { f(); } catch (const std::logic_error&) { rejected=true; }
  check(rejected);
}
int main() {
  // Equal actor/incarnation metadata does not confer equal domain authority.
  ActorArena a(77,1), b(77,1);
  auto ta=a.begin_turn(77,1), tb=b.begin_turn(77,1);
  auto ha=a.allocate(ta,1), hb=b.allocate(tb,1);
  check(ha.domain!=hb.domain && ha.slot==hb.slot && ha.generation==hb.generation);
  std::array<std::byte,1> av{std::byte{17}}, bv{std::byte{29}}, out{};
  a.write(ta,ha,av); b.write(tb,hb,bv);
  std::size_t foreign=0, stale=0, rounds=0;
  ActorArena::Scratch old_a{}, old_b{};
  for(std::size_t i=0;i<128;++i) {
    if(i) {
      denied([&]{a.scratch_read(ta,old_a,out);}); ++stale;
      denied([&]{b.scratch_read(tb,old_b,out);}); ++stale;
    }
    auto sa=a.scratch_alloc(ta,1), sb=b.scratch_alloc(tb,1);
    check(sa.offset==sb.offset && sa.length==sb.length && sa.epoch==sb.epoch && sa.domain!=sb.domain);
    a.scratch_read(ta,sa,out); check(out[0]==std::byte{0});
    b.scratch_read(tb,sb,out); check(out[0]==std::byte{0});
    a.scratch_write(ta,sa,av); b.scratch_write(tb,sb,bv);
    denied([&]{a.read(ta,hb,out);}); ++foreign;
    denied([&]{b.read(tb,ha,out);}); ++foreign;
    denied([&]{a.read(tb,ha,out);}); ++foreign;
    denied([&]{b.read(ta,hb,out);}); ++foreign;
    denied([&]{a.scratch_read(ta,sb,out);}); ++foreign;
    denied([&]{b.scratch_read(tb,sa,out);}); ++foreign;
    denied([&]{a.scratch_write(ta,sb,bv);}); ++foreign;
    denied([&]{b.scratch_write(tb,sa,av);}); ++foreign;
    if(i) {
      denied([&]{a.scratch_read(ta,old_a,out);}); ++stale;
      denied([&]{b.scratch_read(tb,old_b,out);}); ++stale;
    }
    a.read(ta,ha,out); check(out==av);
    b.read(tb,hb,out); check(out==bv);
    a.scratch_read(ta,sa,out); check(out==av);
    b.scratch_read(tb,sb,out); check(out==bv);
    old_a=sa; old_b=sb; ++rounds;
    a.end_turn(ta); b.end_turn(tb);
    ta=a.begin_turn(77,1); tb=b.begin_turn(77,1);
  }
  a.drop(ta,ha); b.drop(tb,hb);
  a.end_turn(ta); b.end_turn(tb); a.retire(); b.retire();
  check(rounds==128 && foreign==1024 && stale==508);
  std::printf("FORGE_DOMAIN_ISOLATION rounds=%zu foreign=%zu stale=%zu\n",rounds,foreign,stale);
}
