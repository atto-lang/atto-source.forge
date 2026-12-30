#pragma once
// Host-only fixed-capacity actor-owned byte arena, not guest allocation lowering.
// Every actor, including a SHARED actor, owns its own persistent and scratch space.
#include "runtime/MonotonicDomainV1.hpp"
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <limits>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <thread>
namespace oresforge::runtime {
namespace detail {
// Only integer address arithmetic. Caller still owns validity and lifetime
// of the external span; this gate denies aliasing this entire arena object.
inline bool external_copy_span_disjoint(std::uintptr_t source, std::size_t length,
                                        std::uintptr_t owner, std::size_t owner_bytes) noexcept {
  if (length == 0) return true;
  constexpr auto max = std::numeric_limits<std::uintptr_t>::max();
  if (source == 0 || owner == 0 || owner_bytes == 0 ||
      length > max - source || owner_bytes > max - owner) return false;
  return source >= owner + owner_bytes || owner >= source + length;
}
} // namespace detail

class ActorArena final {
 public:
  // Type-level admission: these are issued authority tickets, not
  // forgeable public aggregates. Trusted host callers may copy an issued
  // ticket, but cannot construct an arbitrary (domain,slot,generation) to
  // probe other live allocations or synthesize a turn/scratch authority.
  // This is only C++ API hardening, NOT guest ref32 or cryptographic handles.
  struct Turn {
    Turn(const Turn&) = default;
    Turn& operator=(const Turn&) = default;
    // Comparing issued tickets reveals no field and cannot create one.
    friend bool operator==(const Turn&, const Turn&) = default;
   private:
    friend class ActorArena;
    Turn(std::uint64_t d, std::uint64_t e) : domain(d), epoch(e) {}
    std::uint64_t domain, epoch;
  };
  struct Handle {
    Handle(const Handle&) = default;
    Handle& operator=(const Handle&) = default;
   private:
    friend class ActorArena;
    Handle(std::uint64_t d, std::uint64_t g, std::size_t s)
        : domain(d), generation(g), slot(s) {}
    std::uint64_t domain, generation;
    std::size_t slot;
  };
  struct Scratch {
    Scratch(const Scratch&) = default;
    Scratch& operator=(const Scratch&) = default;
   private:
    friend class ActorArena;
    Scratch(std::uint64_t d, std::uint64_t e,
            std::size_t o, std::size_t n)
        : domain(d), epoch(e), offset(o), length(n) {}
    std::uint64_t domain, epoch;
    std::size_t offset, length;
  };
  static constexpr std::size_t Slots = 64;
  static constexpr std::size_t SlotBytes = 256;
  static constexpr std::size_t ScratchBytes = 16 * 1024;
  explicit ActorArena(std::uint64_t actor, std::uint64_t incarnation)
      : actor_(actor), incarnation_(incarnation),
        domain_(next_domain_.try_issue()) {
    if (!actor || !incarnation || !domain_ ||
        domain_ == std::numeric_limits<std::uint64_t>::max())
      throw std::invalid_argument("invalid actor arena identity");
  }
  ActorArena(const ActorArena&) = delete;
  ActorArena& operator=(const ActorArena&) = delete;
  ~ActorArena() noexcept {
    // A live carrier must be quiesced by CONTROL before destruction. Never
    // scrub concurrently with an admitted turn or park awaiting its mutex.
    std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
    if (!lock.owns_lock() || active_) std::terminate();
    scrub();
  }

  Turn begin_turn(std::uint64_t actor, std::uint64_t incarnation) {
    std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
    if (!lock.owns_lock()) throw std::logic_error("actor arena busy");
    if (retired_ || active_ || actor != actor_ || incarnation != incarnation_ ||
        epoch_ == std::numeric_limits<std::uint64_t>::max())
      throw std::logic_error("actor arena admission denied");
    active_ = true;
    owner_ = std::this_thread::get_id();
    return {domain_, ++epoch_};
  }
  void end_turn(Turn turn) {
    std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
    if (!lock.owns_lock()) throw std::logic_error("actor arena busy");
    require_turn(turn);
    zero_bytes(scratch_.data(), scratch_.size());
    scratch_top_ = 0;
    active_ = false;
    owner_ = {};
  }
  Handle allocate(Turn turn, std::size_t length) {
    std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
    if (!lock.owns_lock()) throw std::logic_error("actor arena busy");
    require_turn(turn);
    if (length == 0 || length > SlotBytes) throw std::out_of_range("slot length");
    for (std::size_t i = 0; i < Slots; ++i) {
      auto& s = slots_[i];
      if (s.live || !s.generation) continue;
      s.live = true;
      s.length = length;
      zero_bytes(s.data.data(), s.data.size());
      return {domain_, s.generation, i};
    }
    throw std::out_of_range("actor arena quota");
  }
  // Trusted host import of already validated, independently staged bytes.
  // No guest pointer/graph/ownership proof is implied by a raw span. The
  // caller must keep staging live and immutable through this operation.
  // Quota exhaustion returns None without publishing or consuming a slot.
  // Invalid input/turn is rejected; the carrier never waits for capacity.
  std::optional<Handle> try_allocate_copy(Turn turn, std::span<const std::byte> bytes) {
    std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
    if (!lock.owns_lock()) throw std::logic_error("actor arena busy");
    require_turn(turn);
    if (bytes.empty() || bytes.size() > SlotBytes) throw std::out_of_range("slot length");
    require_external_buffer(bytes.data(), bytes.size());
    for (std::size_t i = 0; i < Slots; ++i) {
      auto& s = slots_[i];
      if (s.live || !s.generation) continue;
      zero_bytes(s.data.data(), s.data.size());
      std::memcpy(s.data.data(), bytes.data(), bytes.size());
      s.length = bytes.size();
      s.live = true;
      return Handle{domain_, s.generation, i};
    }
    return std::nullopt;
  }
  void write(Turn turn, Handle handle, std::span<const std::byte> bytes) {
    std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
    if (!lock.owns_lock()) throw std::logic_error("actor arena busy");
    auto& s = slot(turn, handle);
    if (bytes.size() != s.length) throw std::out_of_range("write length");
    require_external_buffer(bytes.data(), bytes.size());
    std::memcpy(s.data.data(), bytes.data(), bytes.size());
  }
  void read(Turn turn, Handle handle, std::span<std::byte> out) {
    std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
    if (!lock.owns_lock()) throw std::logic_error("actor arena busy");
    auto& s = slot(turn, handle);
    if (out.size() != s.length) throw std::out_of_range("read length");
    require_external_buffer(out.data(), out.size());
    std::memcpy(out.data(), s.data.data(), out.size());
  }
  // Owned byte Copy/None host primitive; never exposes a live arena view.
  // An absent index does not bypass actor turn or generation authentication.
  // This is not yet AttoLang source-level Option/ReadLoan lowering.
  std::optional<std::byte> try_read_byte(Turn turn, Handle handle,
                                         std::int64_t index) {
    std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
    if (!lock.owns_lock()) throw std::logic_error("actor arena busy");
    auto& s = slot(turn, handle);
    if (index < 0 || static_cast<std::uint64_t>(index) >= s.length)
      return std::nullopt;
    return s.data[static_cast<std::size_t>(index)];
  }
  void drop(Turn turn, Handle handle) {
    std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
    if (!lock.owns_lock()) throw std::logic_error("actor arena busy");
    auto& s = slot(turn, handle);
    zero_bytes(s.data.data(), s.data.size());
    s.live = false;
    s.length = 0;
    s.generation = s.generation == std::numeric_limits<std::uint64_t>::max()
        ? 0 : s.generation + 1;
  }
  Scratch scratch_alloc(Turn turn, std::size_t length) {
    std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
    if (!lock.owns_lock()) throw std::logic_error("actor arena busy");
    require_turn(turn);
    if (!length || length > ScratchBytes - scratch_top_)
      throw std::out_of_range("scratch quota");
    const auto offset = scratch_top_;
    scratch_top_ += length;
    return {domain_, epoch_, offset, length};
  }
  void scratch_write(Turn turn, Scratch h, std::span<const std::byte> bytes) {
    std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
    if (!lock.owns_lock()) throw std::logic_error("actor arena busy");
    require_scratch(turn, h, bytes.size());
    require_external_buffer(bytes.data(), bytes.size());
    std::memcpy(scratch_.data() + h.offset, bytes.data(), bytes.size());
  }
  void scratch_read(Turn turn, Scratch h, std::span<std::byte> out) {
    std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
    if (!lock.owns_lock()) throw std::logic_error("actor arena busy");
    require_scratch(turn, h, out.size());
    require_external_buffer(out.data(), out.size());
    std::memcpy(out.data(), scratch_.data() + h.offset, out.size());
  }
  void retire() {
    std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
    if (!lock.owns_lock()) throw std::logic_error("actor arena busy");
    if (retired_) return;
    if (active_) throw std::logic_error("active actor turn blocks retirement");
    retired_ = true;
    scrub();
  }
 private:
  struct Slot {
    std::array<std::byte, SlotBytes> data{};
    std::uint64_t generation = 1;
    std::size_t length = 0;
    bool live = false;
  };
  inline static MonotonicDomainV1 next_domain_{};
  std::uint64_t actor_, incarnation_, domain_, epoch_ = 0;
  std::array<Slot, Slots> slots_{};
  std::array<std::byte, ScratchBytes> scratch_{};
  std::size_t scratch_top_ = 0;
  std::mutex mutex_;
  std::thread::id owner_{};
  bool active_ = false, retired_ = false;
  void require_external_buffer(const std::byte* p, std::size_t length) const {
    if (!detail::external_copy_span_disjoint(reinterpret_cast<std::uintptr_t>(p),
          length, reinterpret_cast<std::uintptr_t>(this), sizeof(*this)))
      throw std::logic_error("external copy aliases private actor arena");
  }
  void require_turn(Turn t) const {
    if (!active_ || retired_ || owner_ != std::this_thread::get_id() ||
        t.domain != domain_ || t.epoch != epoch_)
      throw std::logic_error("wrong or stale actor turn");
  }
  Slot& slot(Turn t, Handle h) {
    require_turn(t);
    if (h.domain != domain_ || h.slot >= Slots) throw std::logic_error("foreign handle");
    auto& s = slots_[h.slot];
    if (!s.live || s.generation != h.generation) throw std::logic_error("stale handle");
    return s;
  }
  void require_scratch(Turn t, Scratch h, std::size_t bytes) const {
    require_turn(t);
    if (h.domain != domain_ || h.epoch != epoch_ || h.offset > scratch_top_ ||
        h.length != bytes || h.length > scratch_top_ - h.offset)
      throw std::logic_error("stale or oversized scratch");
  }
  // Volatile stores make security zeroization observable to the compiler even
  // during final destruction and prevent deletion of dead-store clearing.
  static void zero_bytes(std::byte* p, std::size_t length) noexcept {
    volatile std::byte* bytes = p;
    for (std::size_t i = 0; i < length; ++i) bytes[i] = std::byte{0};
  }
  void scrub() noexcept {
    for (auto& s : slots_) {
      zero_bytes(s.data.data(), s.data.size());
      s.live = false;
      s.length = 0;
    }
    zero_bytes(scratch_.data(), scratch_.size());
    scratch_top_ = 0;
  }
};
} // namespace oresforge::runtime
