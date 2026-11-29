#include "runtime/actor_arena.hpp"
#include <array>
#include <cstdio>
#include <stdexcept>
using oresforge::runtime::ActorArena;
static void check(bool ok) { if (!ok) throw std::runtime_error("slot reuse invariant"); }
template<class F> static void stale_denied(F f) {
  bool denied=false;
  try { f(); } catch (const std::logic_error&) { denied=true; }
  check(denied);
}
static std::byte marker(std::size_t slot, std::size_t round, std::size_t i) {
  return static_cast<std::byte>((slot*13+round*31+i*7+1)%251+1);
}
int main() {
  ActorArena arena(1,1);
  constexpr auto slots=ActorArena::Slots;
  constexpr auto bytes=ActorArena::SlotBytes;
  static_assert(slots==64 && bytes==256);
  std::array<ActorArena::Handle,slots> handles{};
  std::array<std::size_t,slots> lengths{}, versions{};
  std::array<std::byte,bytes> data{}, out{};
  std::size_t replacements=0, stale=0, observations=0;
  auto turn=arena.begin_turn(1,1);
  auto write_pattern=[&](std::size_t s) {
    for(std::size_t i=0;i<lengths[s];++i) data[i]=marker(s,versions[s],i);
    arena.write(turn,handles[s],std::span<const std::byte>(data).first(lengths[s]));
  };
  auto verify_all=[&] {
    for(std::size_t s=0;s<slots;++s) {
      arena.read(turn,handles[s],std::span<std::byte>(out).first(lengths[s]));
      for(std::size_t i=0;i<lengths[s];++i) check(out[i]==marker(s,versions[s],i));
      ++observations;
    }
  };
  for(std::size_t s=0;s<slots;++s) {
    lengths[s]=s+1;
    handles[s]=arena.allocate(turn,lengths[s]);
    check(handles[s].slot==s);
    write_pattern(s);
  }
  for(std::size_t round=1;round<=64;++round) {
    arena.end_turn(turn);
    turn=arena.begin_turn(1,1);
    verify_all();
    for(std::size_t j=0;j<slots;++j) {
      const auto s=(j*17+round)%slots; // permutation of all 64 slots
      const auto previous=handles[s];
      arena.drop(turn,previous);
      stale_denied([&]{(void)arena.try_read_byte(turn,previous,0);}); ++stale;
      lengths[s]=1+(s*17+round*31)%bytes;
      versions[s]=round;
      handles[s]=arena.allocate(turn,lengths[s]);
      check(handles[s].domain==previous.domain && handles[s].slot==previous.slot &&
            handles[s].generation==previous.generation+1);
      auto dst=std::span<std::byte>(out).first(lengths[s]);
      arena.read(turn,handles[s],dst);
      for(auto v:dst) check(v==std::byte{0});
      stale_denied([&]{(void)arena.try_read_byte(turn,previous,0);}); ++stale;
      write_pattern(s);
      ++replacements;
      verify_all();
    }
  }
  for(const auto h:handles) arena.drop(turn,h);
  arena.end_turn(turn); arena.retire();
  check(replacements==4096 && stale==8192 && observations==266240);
  std::printf("FORGE_SLOT_REUSE replacements=%zu stale=%zu observations=%zu\n",replacements,stale,observations);
}
