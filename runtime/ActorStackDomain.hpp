#pragma once
#include "runtime/OwnedVersionedLeftRightSnapshotV1.h"

// Native Forge host-runtime substrate: Linux x86-64 only. This is NOT
// isolation from malicious native code, source-actor lowering or self-hosting.
#if !defined(__linux__) || !defined(__x86_64__)
#error "ActorStackDomain v1 requires Linux x86-64; other targets must fail closed"
#endif

#include "runtime/ActorIncarnationMemoryV1.hpp"
#include "runtime/CooperationBudget.hpp"
#include "runtime/CarrierLifetimeIdentity.hpp"
#include <optional>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <functional>
#include <limits>
#include <memory>
#include <stdexcept>
#include <thread>
#include <utility>
#include <ucontext.h>
#include <sys/mman.h>
#include <unistd.h>

// Keep compiler-specific feature operators inside their own preprocessor
// branch: GCC must not parse Clang's function-like __has_feature operator.
#if defined(__SANITIZE_ADDRESS__)
#define ORESFORGE_ACTOR_ASAN 1
#elif defined(__clang__)
#if __has_feature(address_sanitizer)
#define ORESFORGE_ACTOR_ASAN 1
#else
#define ORESFORGE_ACTOR_ASAN 0
#endif
#else
#define ORESFORGE_ACTOR_ASAN 0
#endif

#if ORESFORGE_ACTOR_ASAN
extern "C" void __sanitizer_start_switch_fiber(void**, const void*, std::size_t);
extern "C" void __sanitizer_finish_switch_fiber(void*, const void**, std::size_t*);
#endif

namespace oresforge::runtime {

// An opaque logical heap allocation, never a transferable pointer.
// Its fields cannot be synthesized by native users through the public API.
class ActorHeapHandle final {
  friend class ActorStackDomain;
  const void* owner_ = nullptr;
  std::uint64_t incarnation_ = 0;
  std::uint32_t slot_ = 0;
  std::uint64_t version_ = 0;
  ActorHeapHandle(const void* owner, std::uint64_t incarnation,
                  std::uint32_t slot, std::uint64_t version) noexcept
      : owner_(owner), incarnation_(incarnation), slot_(slot), version_(version) {}
 public:
  ActorHeapHandle() = default;
};

class ActorStackDomain final {
 public:
  static constexpr std::size_t kMinStackBytes = 64 * 1024;
  static constexpr std::size_t kMaxStackBytes = 8 * 1024 * 1024;
  static constexpr std::size_t kMaxHeapBytes = 16 * 1024 * 1024;
  static constexpr std::size_t kMaxSlots = 1024;

  ActorStackDomain(std::uint64_t actor_id, std::size_t stack_bytes,
                   std::size_t heap_bytes, std::optional<std::uint64_t> lifetime_fuel=std::nullopt,
                   ActorMemoryAggregateBudgetV1& aggregate=ActorMemoryAggregateBudgetV1::process())
      : actor_id_(actor_id), owner_thread_(), aggregate_(aggregate) {
    if (actor_id == 0 || stack_bytes < kMinStackBytes ||
        stack_bytes > kMaxStackBytes || heap_bytes == 0 ||
        heap_bytes > kMaxHeapBytes)
      throw std::invalid_argument("invalid actor memory budget");
    if(lifetime_fuel) cooperation_.emplace(*lifetime_fuel);
    const auto page = ::sysconf(_SC_PAGESIZE);
    if (page <= 0) throw std::runtime_error("page size unavailable");
    page_size_ = static_cast<std::size_t>(page);
    if (stack_bytes > std::numeric_limits<std::size_t>::max() - (page_size_ - 1))
      throw std::invalid_argument("actor stack rounding overflow");
    stack_size_ = ((stack_bytes + page_size_ - 1) / page_size_) * page_size_;
    if (stack_size_ > kMaxStackBytes || page_size_ > std::numeric_limits<std::size_t>::max()/2 ||
        stack_size_ > std::numeric_limits<std::size_t>::max() - 2 * page_size_)
      throw std::invalid_argument("actor stack address overflow");
    map_size_ = stack_size_ + 2 * page_size_;
    if (heap_bytes > std::numeric_limits<std::size_t>::max() - map_size_)
      throw std::invalid_argument("aggregate actor memory size overflow");
    // Charge the existing process-wide bounded actor-memory ledger BEFORE
    // any mapped stack or heap allocation. Logical frames and physical
    // stack domains must share the same fail-closed process admission gate.
    const auto bytes = map_size_ + heap_bytes;
    auto& process = ActorMemoryAggregateBudgetV1::process();
    process.reserve(bytes);
    try {
      if (&aggregate_ != &process) aggregate_.reserve(bytes);
    } catch (...) {
      process.refund(bytes);
      throw;
    }
    charged_bytes_ = bytes;
    void* region = ::mmap(nullptr, map_size_, PROT_NONE,
                          MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (region == MAP_FAILED) {
      refund_charge();
      throw std::runtime_error("actor stack mmap failed");
    }
    region_ = region;
    stack_base_ = static_cast<std::byte*>(region_) + page_size_;
    if (::mprotect(stack_base_, stack_size_, PROT_READ | PROT_WRITE) != 0) {
      if (::munmap(region_, map_size_) != 0) std::terminate();
      region_ = nullptr;
      refund_charge();
      throw std::runtime_error("actor stack mprotect failed");
    }
    try {
      heap_ = std::make_unique<std::byte[]>(heap_bytes);
      std::memset(heap_.get(), 0, heap_bytes);
      heap_size_ = heap_bytes;
      incarnation_ = issue_incarnation();
    } catch (...) {
      if (heap_) secure_wipe(heap_.get(), heap_size_);
      heap_.reset();
      if (::munmap(region_, map_size_) != 0) std::terminate();
      region_ = nullptr;
      refund_charge();
      throw;
    }
  }

  ActorStackDomain(const ActorStackDomain&) = delete;
  ActorStackDomain& operator=(const ActorStackDomain&) = delete;
  ActorStackDomain(ActorStackDomain&&) = delete;
  ActorStackDomain& operator=(ActorStackDomain&&) = delete;
  ~ActorStackDomain() noexcept {
    // Destroying a live stack from its own execution context would unmap
    // return addresses. Concurrent destruction also requires owner fencing.
    if (!owner_thread_.matches_current() || active_ == this || in_turn_ || state_ == TaskState::Suspended) std::terminate();
    scrub_and_unmap();
  }

  std::uint64_t actor_id() const noexcept { return actor_id_; }
  std::size_t stack_capacity() const noexcept { return stack_size_; }
  std::size_t heap_capacity() const noexcept { return heap_size_; }
  bool contains_stack_address(const void* addr) const noexcept {
    const auto p = reinterpret_cast<std::uintptr_t>(addr);
    const auto b = reinterpret_cast<std::uintptr_t>(stack_base_);
    return region_ && p >= b && p - b < stack_size_;
  }

  enum class TaskState { Idle, Running, Suspended, Finished };
  class Cancelled final : public std::runtime_error {
   public: Cancelled() : std::runtime_error("actor task cancelled") {}
  };

  TaskState task_state() const noexcept { return state_; }
  static bool inside_actor_turn() noexcept { return active_ != nullptr; }

  // One-shot native callback with its own physical stack. A normal run_turn
  // cannot suspend; resumable tasks use start_task/resume_task instead.
  void run_turn(std::function<void(ActorStackDomain&)> callback) {
    prepare(std::move(callback), false);
    try {
      switch_to_actor();
    } catch (...) {
      state_ = TaskState::Idle;
      throw;
    }
    state_ = TaskState::Idle;
  }

  // Single-owner carrier, same-thread, stackful native continuations.
  // When yielded, all stack locals persist on the actor's private stack.
  // No migration, source-language actor lowering or preemption is implied.
  TaskState start_task(std::function<void(ActorStackDomain&)> callback) {
    prepare(std::move(callback), true);
    return switch_to_actor();
  }
  TaskState resume_task() {
    require_owner();
    if (!alive_ || state_ != TaskState::Suspended || in_turn_ || active_)
      throw std::logic_error("actor continuation admission denied");
    state_ = TaskState::Running;
    if(cooperation_) cooperation_->begin_dispatch();
    return switch_to_actor();
  }
  // Explicit trusted pre-work hook; not automatic native instrumentation.
  // On a full dispatch, park before admission, then retry after redispatch.
  [[nodiscard]] bool charge_work(std::uint64_t weight=1) {
    require_turn();
    if(!cooperation_ || !resumable_)
      throw std::logic_error("metered resumable actor required");
    if(cancel_requested_) throw Cancelled{};
    auto result=cooperation_->admit_operation(weight);
    if(result==CooperationBudget::Admission::DispatchFull) {
      yield();
      result=cooperation_->admit_operation(weight);
      if(result==CooperationBudget::Admission::DispatchFull)
        throw std::logic_error("cooperation dispatch did not reset");
    }
    return result==CooperationBudget::Admission::Poll;
  }
  // Trusted host maintenance operation. Precharge one slot inspection
  // and one possible fixed-size replica copy as separate operation units.
  // charge_work may park or cancel BEFORE touching the store. The store
  // is owned for the full callback lifetime; no reader lease crosses yield.
  template<class T,std::size_t N>
  [[nodiscard]] auto repair_metadata(oreslang::OwnedVersionedLeftRightSnapshotV1<T,N>& store)
      -> typename oreslang::OwnedVersionedLeftRightSnapshotV1<T,N>::BudgetStep {
    (void)charge_work(2);
    return store.try_step_budgeted(1);
  }
  void yield() {
    require_turn();
    if (!resumable_ || state_ != TaskState::Running)
      throw std::logic_error("only a resumable actor task may yield");
    state_ = TaskState::Suspended;
    in_turn_ = false;
    active_ = nullptr;
#if ORESFORGE_ACTOR_ASAN
    __sanitizer_start_switch_fiber(&actor_fake_stack_, caller_stack_base_,
                                   caller_stack_bytes_);
#endif
    if (::swapcontext(&actor_ctx_, &caller_ctx_) != 0)
      std::terminate(); // Cannot recover safely from a broken saved context.
#if ORESFORGE_ACTOR_ASAN
    __sanitizer_finish_switch_fiber(actor_fake_stack_, nullptr, nullptr);
#endif
    active_ = this;
    in_turn_ = true;
    state_ = TaskState::Running;
    if (cancel_requested_) throw Cancelled{};
  }
  // Cancellation may be latched for a suspended task or by its own active
  // resumable callback. A resumed yield throws on the actor stack.
  // Catch-all native callbacks can suppress cancellation, so callers must
  // verify Finished before releasing resources.
  void request_cancel() {
    require_owner();
    if (state_ != TaskState::Suspended &&
        !(state_==TaskState::Running && active_==this && in_turn_ && resumable_))
      throw std::logic_error("only suspended or own running resumable actor tasks may be cancelled");
    cancel_requested_ = true;
  }

  ActorHeapHandle allocate(std::size_t bytes) {
    require_turn();
    if (!bytes || bytes>heap_size_)
      throw std::length_error("actor heap exhausted");
    // Recycle metadata only with a strictly newer generation. A saturated
    // slot is retired permanently; no tombstone allocation or wrap.
    std::size_t index=0;
    while(index<slots_used_ && (slots_[index].live ||
          slots_[index].version==std::numeric_limits<std::uint64_t>::max())) ++index;
    if(index==kMaxSlots) throw std::length_error("actor heap slot exhaustion");
    // Fixed sorted live-index table: first fit in O(kMaxSlots), no host
    // allocation, no movement of live allocations, no dangling raw pointers.
    std::size_t offset=0, position=0;
    for(;position<live_count_;++position) {
      const auto& next=slots_[live_order_[position]];
      if(bytes<=next.offset-offset) break;
      offset=next.offset+next.size;
    }
    if(bytes>heap_size_-offset) throw std::length_error("actor heap exhausted");
    // Everything above is read-only admission. Publish only after success.
    const auto slot=static_cast<std::uint32_t>(index);
    const auto version=slots_[index].version+1;
    for(std::size_t i=live_count_;i>position;--i) live_order_[i]=live_order_[i-1];
    live_order_[position]=slot;
    ++live_count_;
    if(index==slots_used_) ++slots_used_;
    slots_[index]=Slot{offset,bytes,version,true};
    return ActorHeapHandle(this,incarnation_,slot,version);
  }
  void write(ActorHeapHandle h, std::size_t offset, const void* src, std::size_t bytes) {
    Slot& s = checked_slot(h);
    if (offset > s.size || bytes > s.size - offset || (bytes && !src))
      throw std::out_of_range("actor heap write bounds");
    if (bytes) std::memcpy(heap_.get() + s.offset + offset, src, bytes);
  }
  void read(ActorHeapHandle h, std::size_t offset, void* dst, std::size_t bytes) {
    Slot& s = checked_slot(h);
    if (offset > s.size || bytes > s.size - offset || (bytes && !dst))
      throw std::out_of_range("actor heap read bounds");
    if (bytes) std::memcpy(dst, heap_.get() + s.offset + offset, bytes);
  }
  void release(ActorHeapHandle h) {
    Slot& s = checked_slot(h);
    secure_wipe(heap_.get() + s.offset, s.size);
    s.live = false;
    std::size_t pos=0;
    while(pos<live_count_ && live_order_[pos]!=h.slot_) ++pos;
    if(pos==live_count_) std::terminate(); // internal invariant, never guest input
    for(;pos+1<live_count_;++pos) live_order_[pos]=live_order_[pos+1];
    --live_count_;
  }
  // Stop only after a completed turn; no outstanding native callback may use
  // this domain. Nothing is allowed to run after STOP.
  void stop() {
    require_owner();
    if (active_ == this || in_turn_ || state_ == TaskState::Suspended)
      throw std::logic_error("cannot stop live or suspended actor");
    if (!alive_) return;
    scrub_and_unmap();
  }

 private:
  struct Slot {std::size_t offset = 0, size = 0; std::uint64_t version = 0; bool live = false;};
  static inline std::atomic<std::uint64_t> next_incarnation_{1};
  static std::uint64_t issue_incarnation() {
    auto next=next_incarnation_.load(std::memory_order_relaxed);
    for (;;) {
      if (!next || next==std::numeric_limits<std::uint64_t>::max())
        throw std::overflow_error("actor incarnation exhausted");
      if (next_incarnation_.compare_exchange_weak(next,next+1,std::memory_order_relaxed))
        return next;
    }
  }
  static inline thread_local ActorStackDomain* active_ = nullptr;
  std::uint64_t actor_id_, incarnation_ = 0;
  const CarrierLifetimeIdentity owner_thread_;
  // Caller-owned scope budget must outlive this domain, as for logical frames.
  ActorMemoryAggregateBudgetV1& aggregate_;
  std::size_t page_size_ = 0, stack_size_ = 0, map_size_ = 0;
  std::size_t charged_bytes_ = 0;
  void* region_ = nullptr;
  std::byte* stack_base_ = nullptr;
  std::unique_ptr<std::byte[]> heap_;
  std::size_t heap_size_ = 0, slots_used_ = 0, live_count_ = 0;
  std::array<Slot, kMaxSlots> slots_{};
  std::array<std::uint32_t,kMaxSlots> live_order_{};
  ucontext_t actor_ctx_{}, caller_ctx_{};
  std::function<void(ActorStackDomain&)> callback_;
  TaskState state_ = TaskState::Idle;
  std::optional<CooperationBudget> cooperation_;
  bool resumable_ = false, cancel_requested_ = false;
  std::exception_ptr callback_error_;
#if ORESFORGE_ACTOR_ASAN
  void* caller_fake_stack_ = nullptr;
  void* actor_fake_stack_ = nullptr;
  const void* caller_stack_base_ = nullptr;
  std::size_t caller_stack_bytes_ = 0;
#endif
  bool in_turn_ = false, alive_ = true;

  static void secure_wipe(void* ptr, std::size_t len) noexcept {
    auto* p = static_cast<volatile unsigned char*>(ptr);
    while (len--) *p++ = 0;
  }
  void refund_charge() noexcept {
    if (!charged_bytes_) return;
    auto& process = ActorMemoryAggregateBudgetV1::process();
    if (&aggregate_ != &process) aggregate_.refund(charged_bytes_);
    process.refund(charged_bytes_);
    charged_bytes_ = 0;
  }
  void scrub_and_unmap() noexcept {
    if (heap_) secure_wipe(heap_.get(), heap_size_);
    heap_.reset();
    heap_size_ = slots_used_ = live_count_ = 0;
    if (region_) {
      secure_wipe(stack_base_, stack_size_);
      if (::munmap(region_, map_size_) != 0) std::terminate();
      region_ = nullptr;
      stack_base_ = nullptr;
    }
    refund_charge();
    alive_ = false;
  }
  void require_owner() const {
    if (!owner_thread_.matches_current())
      throw std::logic_error("actor stack cannot migrate between carriers");
  }
  void require_turn() const {
    if (!alive_ || active_ != this || !in_turn_)
      throw std::logic_error("actor heap requires own active stack turn");
  }
  Slot& checked_slot(ActorHeapHandle h) {
    require_turn();
    if (h.owner_ != this || h.incarnation_ != incarnation_ ||
        h.slot_ >= slots_used_) throw std::logic_error("foreign/stale actor heap handle");
    Slot& s = slots_[h.slot_];
    if (!s.live || s.version != h.version_)
      throw std::logic_error("retired actor heap handle");
    return s;
  }
  void prepare(std::function<void(ActorStackDomain&)> callback, bool resumable) {
    require_owner();
    if (!alive_ || state_ != TaskState::Idle || in_turn_ || active_ || !callback)
      throw std::logic_error("actor task admission denied");
    callback_ = std::move(callback);
    callback_error_ = nullptr;
    if (::getcontext(&actor_ctx_) != 0) {
      callback_ = {};
      throw std::runtime_error("actor context capture failed");
    }
    actor_ctx_.uc_stack.ss_sp = stack_base_;
    actor_ctx_.uc_stack.ss_size = stack_size_;
    actor_ctx_.uc_stack.ss_flags = 0;
    actor_ctx_.uc_link = &caller_ctx_;
    ::makecontext(&actor_ctx_, &ActorStackDomain::trampoline, 0);
    state_ = TaskState::Running;
    resumable_ = resumable;
    cancel_requested_ = false;
    if(cooperation_) cooperation_->begin_dispatch();
  }
  TaskState switch_to_actor() {
    in_turn_ = true;
    active_ = this;
#if ORESFORGE_ACTOR_ASAN
    __sanitizer_start_switch_fiber(&caller_fake_stack_, stack_base_, stack_size_);
#endif
    if (::swapcontext(&caller_ctx_, &actor_ctx_) != 0) {
      active_ = nullptr;
      in_turn_ = false;
      std::terminate(); // Unrecoverable after an attempted context swap.
    }
#if ORESFORGE_ACTOR_ASAN
    __sanitizer_finish_switch_fiber(caller_fake_stack_, nullptr, nullptr);
#endif
    active_ = nullptr;
    in_turn_ = false;
    if (state_ == TaskState::Finished) {
      callback_ = {};
      if (callback_error_) {
        auto error = std::exchange(callback_error_, nullptr);
        std::rethrow_exception(error);
      }
    }
    return state_;
  }
  static void trampoline() noexcept {
    auto* self = active_;
    if (!self) std::terminate();
#if ORESFORGE_ACTOR_ASAN
    __sanitizer_finish_switch_fiber(nullptr, &self->caller_stack_base_,
                                    &self->caller_stack_bytes_);
#endif
    try { self->callback_(*self); }
    catch (...) { self->callback_error_ = std::current_exception(); }
    self->state_ = TaskState::Finished;
#if ORESFORGE_ACTOR_ASAN
    __sanitizer_start_switch_fiber(nullptr, self->caller_stack_base_,
                                   self->caller_stack_bytes_);
#endif
    // Returning through uc_link restores caller context on its own stack.
  }
};
} // namespace oresforge::runtime
