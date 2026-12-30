#include "runtime/actor_arena.hpp"
#include <array>
#include <cstdio>
#include <limits>
#include <optional>
#include <stdexcept>
using oresforge::runtime::ActorArena;
static void check(bool ok) { if (!ok) throw std::runtime_error("scratch invariant"); }
template<class F> static void capacity_denied(F f) {
  bool denied=false;
  try { f(); } catch (const std::out_of_range&) { denied=true; }
  check(denied);
}
int main() {
  ActorArena arena(1,1);
  constexpr auto cap=ActorArena::ScratchBytes;
  constexpr auto max=std::numeric_limits<std::size_t>::max();
  std::size_t cases=0;
  std::optional<ActorArena::Scratch> prior;
  std::size_t prior_length=0;
  std::array<std::byte,cap> data{}, out{};
  data.fill(std::byte{0xa5});
  for (std::size_t remaining=0; remaining<=64; ++remaining) {
    auto turn=arena.begin_turn(1,1);
    auto prefix=arena.scratch_alloc(turn,cap-remaining);
    const auto prefix_length=cap-remaining;
    auto prefix_data=std::span<const std::byte>(data).first(prefix_length);
    auto prefix_out=std::span<std::byte>(out).first(prefix_length);
    arena.scratch_read(turn,prefix,prefix_out);
    for (auto b:prefix_out) check(b==std::byte{0});
    arena.scratch_write(turn,prefix,prefix_data);
    if (remaining) {
      bool denied=false;
      try { arena.scratch_read(turn,*prior,std::span<std::byte>(out).first(prior_length)); }
      catch (const std::logic_error&) { denied=true; }
      check(denied);
    }
    for (auto bytes:std::array<std::size_t,5>{0,remaining+1,cap+1,max-1,max}) {
      capacity_denied([&]{(void)arena.scratch_alloc(turn,bytes);});
      arena.scratch_read(turn,prefix,prefix_out);
      for(auto b:prefix_out) check(b==std::byte{0xa5});
      ++cases;
    }
    if(remaining) {
      auto tail=arena.scratch_alloc(turn,remaining);
      auto tail_out=std::span<std::byte>(out).first(remaining);
      arena.scratch_read(turn,tail,tail_out);
      for(auto b:tail_out) check(b==std::byte{0});
      arena.scratch_write(turn,tail,std::span<const std::byte>(data).first(remaining));
      // The tail must not overlap the prefix.
      std::array<std::byte,64> cleared{};
      arena.scratch_write(turn,tail,std::span<const std::byte>(cleared).first(remaining));
      arena.scratch_read(turn,prefix,prefix_out);
      for(auto b:prefix_out) check(b==std::byte{0xa5});
    }
    capacity_denied([&]{(void)arena.scratch_alloc(turn,1);});
    ++cases;
    prior=prefix;
    prior_length=prefix_length;
    arena.end_turn(turn);
  }
  arena.retire();
  std::printf("FORGE_SCRATCH_BOUNDARY cases=%zu\n",cases);
  check(cases==390);
}
