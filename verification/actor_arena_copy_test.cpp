#include "runtime/actor_arena.hpp"
#include <array>
#include <cstdio>
#include <optional>
#include <span>
#include <stdexcept>
#include <thread>
#include <atomic>
#include <vector>
using oresforge::runtime::ActorArena;
static void check(bool ok) { if (!ok) throw std::runtime_error("copy admission invariant"); }
template<class F> static void rejects(F&& f) {
  bool rejected = false;
  try { f(); } catch (const std::exception&) { rejected = true; }
  check(rejected);
}
int main() {
  std::array<std::byte, 3> staging{}, output{};
  const std::array<std::byte, 3> value{std::byte{42}, std::byte{7}, std::byte{9}};
  ActorArena receiver(2, 1);
  // Tickets can only be issued by an arena, so there is no empty Handle.
  std::optional<ActorArena::Handle> issued;
  {
    ActorArena source(1, 1);
    const auto t = source.begin_turn(1, 1);
    issued = source.allocate(t, value.size());
    const auto old = *issued;
    source.write(t, old, value);
    source.read(t, old, staging);
    source.drop(t, old);
    source.end_turn(t);
    source.retire();
  }
  const auto old = *issued;
  const auto t = receiver.begin_turn(2, 1);
  rejects([&] { (void)receiver.try_allocate_copy(t, {}); });
  std::array<std::byte, ActorArena::SlotBytes + 1> oversized{};
  rejects([&] { (void)receiver.try_allocate_copy(t, oversized); });
  const auto private_bytes = std::as_bytes(std::span<ActorArena>(&receiver, 1)).first(3);
  rejects([&] { (void)receiver.try_allocate_copy(t, private_bytes); });
  std::atomic<bool> denied{false};
  std::thread foreign([&] {
    try { (void)receiver.try_allocate_copy(t, staging); }
    catch (const std::logic_error&) { denied = true; }
  });
  foreign.join();
  check(denied.load());
  std::vector<ActorArena::Handle> handles;
  while (handles.size() < ActorArena::Slots) {
    const auto copied = receiver.try_allocate_copy(t, staging);
    check(copied.has_value());
    handles.push_back(*copied);
    // The retired source ticket never names a receiver slot.
    rejects([&] { receiver.read(t, old, output); });
  }
  check(!receiver.try_allocate_copy(t, staging));
  staging.fill(std::byte{0});
  for (auto h : handles) {
    receiver.read(t, h, output);
    check(output == value);
  }
  rejects([&] { receiver.read(t, old, output); });
  receiver.drop(t, handles[0]);
  const auto retry = receiver.try_allocate_copy(t, value);
  check(retry.has_value());
  // The slot is reused under a new generation, so the dropped ticket stays dead.
  rejects([&] { receiver.read(t, handles[0], output); });
  receiver.read(t, *retry, output);
  check(output == value);
  receiver.drop(t, *retry);
  for (std::size_t i = 1; i < handles.size(); ++i) receiver.drop(t, handles[i]);
  receiver.end_turn(t);
  const auto next = receiver.begin_turn(2, 1);
  rejects([&] { (void)receiver.try_allocate_copy(t, value); });
  for (std::size_t i = 0; i < 8192; ++i) {
    auto h = receiver.try_allocate_copy(next, value);
    check(h.has_value());
    receiver.read(next, *h, output);
    check(output == value);
    receiver.drop(next, *h);
  }
  receiver.end_turn(next);
  receiver.retire();
  std::puts("PASS: staged copy survives source retirement; quota retry, carrier/turn fencing, 8192 slot reuses");
}
