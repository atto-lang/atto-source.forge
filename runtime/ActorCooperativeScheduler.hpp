#pragma once
// Single-thread carrier scheduler over existing capability-checked Mailbox.
// Native trusted-host callbacks only; not a compiled guest actor scheduler.
// No promise of timer preemption, worker migration, sandboxing or RT allocation.
#include "runtime/ActorStackDomain.hpp"
#include "runtime/CarrierLifetimeIdentity.hpp"
#include "runtime/actor.hpp"
#include "runtime/CoverageSchedulerLifecycleV1.hpp"
#include "runtime/OwnerCompletionPump.hpp"
#include "runtime/SharedSpaceDispatch.hpp"
#include <chrono>
#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <exception>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace oresforge::runtime {
// Host-only explicit admission to the CURRENT single-owner, single-carrier
// cooperative scheduler. This is not source @actor_schedule lowering and
// cannot migrate guarded stackful frames across host threads.
enum class ActorCarrierAffinityV1 : std::uint8_t {
  None = 0, Sticky = 1, Pinned = 2, Dedicated = 3
};
enum class ActorCarrierDomainV1 : std::uint8_t {
  TrustedSingleCarrier = 0, Shared = 1, Isolated = 2, Untrusted = 3
};
struct ActorSchedulingPolicyV1 {
  static constexpr std::uint32_t PoolSize = UINT32_MAX;
  std::uint32_t max_parallelism = 1;
  ActorCarrierAffinityV1 affinity = ActorCarrierAffinityV1::Pinned;
  ActorCarrierDomainV1 domain = ActorCarrierDomainV1::TrustedSingleCarrier;
};
template<std::size_t CoverageCapacity = 0> class BasicActorCooperativeScheduler final {
  using Coverage = coverage_v1::SchedulerLifecycle<CoverageCapacity>;
  // Default absence is a stable empty value, not a moved temporary optional.
  static inline const std::optional<oreslang::runtime::SharedSpaceGate> no_shared_space_{};
 public:
  using Handler = std::function<void(ActorStackDomain&, std::span<const std::uint8_t>,
                                     std::uint64_t&)>;
  explicit BasicActorCooperativeScheduler(
      std::size_t actor_limit = 1024,
      ActorSchedulingPolicyV1 policy = {},
      coverage_v1::Digest coverage_map = {}, coverage_v1::Digest coverage_session = {},
      ActorMemoryAggregateBudgetV1& aggregate = ActorMemoryAggregateBudgetV1::process(),
      const std::optional<oreslang::runtime::SharedSpaceGate>& shared_space = no_shared_space_)
      : owner_(), dispatch_(shared_space), actor_limit_(actor_limit),
        aggregate_(aggregate), coverage_(coverage_map, coverage_session) {
    if (!actor_limit || actor_limit > 65536)
      throw std::invalid_argument("invalid scheduler actor quota");
    // Only an exact one-carrier, pinned trusted host policy is implemented.
    // PoolSize and even Fixed(2) would otherwise be silently misrepresented
    // by this thread-confined stackful continuation runtime.
    if (policy.max_parallelism != 1 ||
        policy.affinity != ActorCarrierAffinityV1::Pinned ||
        policy.domain != ActorCarrierDomainV1::TrustedSingleCarrier)
      throw std::invalid_argument("FORGE_ACTOR_ELASTIC_POLICY_UNSUPPORTED");
    runnable_.resize(actor_limit); // no allocation needed during wakeup
    // Attach only after all constructor validation and allocations succeed.
    if(dispatch_.bound()) dispatch_.attach_participant();
  }
  BasicActorCooperativeScheduler(const BasicActorCooperativeScheduler&) = delete;
  BasicActorCooperativeScheduler& operator=(const BasicActorCooperativeScheduler&) = delete;

  // This is a single-owner host lifecycle census, not a guest probe API.
  void freeze_coverage() requires (CoverageCapacity != 0) {
    require_owner(); require_outside_dispatch(); coverage_.freeze();
  }
  coverage_v1::Status coverage_snapshot(coverage_v1::LifecycleHits& out) const
      requires (CoverageCapacity != 0) {
    require_owner(); require_outside_dispatch();
    if (!live_.empty()) return coverage_v1::Status::Pending;
    return coverage_.snapshot(out);
  }

  coverage_v1::Status coverage_publish(coverage_v1::LifecycleHits& out)
      requires (CoverageCapacity != 0) {
    require_owner(); require_outside_dispatch();
    if (!live_.empty()) return coverage_v1::Status::Pending;
    return coverage_.publish(out);
  }
  bool coverage_failed() const requires (CoverageCapacity != 0) {
    require_owner(); require_outside_dispatch(); return coverage_.failed();
  }

  // Strictly increasing positive host IDs; no retired-ID tombstones.
  // Failed construction never consumes an ID; exhaustion fails closed.
  ActorRef spawn(std::uint64_t id, std::size_t stack_bytes, std::size_t heap_bytes,
                 Handler handler, std::size_t mailbox_messages = 64,
                 std::size_t mailbox_bytes = 64 * 1024,
                 std::optional<std::uint64_t> lifetime_fuel = std::nullopt) {
    require_owner();
    require_outside_dispatch();
    dispatch_.require_live();
    if (!id || !handler || live_.size() >= actor_limit_ || id <= last_admitted_id_)
      throw std::logic_error("actor scheduler admission denied");
    auto entry = std::make_unique<Actor>(id, stack_bytes, heap_bytes,
                                         mailbox_messages, mailbox_bytes,
                                         std::move(handler),lifetime_fuel,aggregate_);
    const auto ref = entry->mailbox.ref();
    // No construction callback runs on the parent's native stack.
    const auto inserted=live_.emplace(id,std::move(entry));
    if (!inserted.second) throw std::logic_error("duplicate actor identity");
    if constexpr (CoverageCapacity != 0) {
      // Transactional: no roster entry before successful construction and
      // insertion; deny and destroy the unstarted actor before publication.
      if (!coverage_.admit(id)) {
        live_.erase(inserted.first);
        throw std::logic_error("coverage lifetime roster admission denied");
      }
    }
    last_admitted_id_=id;
    return ref;
  }

  void send(const ActorRef& recipient, std::span<const std::uint8_t> message) {
    require_owner();
    auto it = live_.find(recipient.id);
    if (it == live_.end()) throw std::logic_error("stale/foreign actor destination");
    // Authenticate before exposing whether ingress is gracefully closed.
    if (!it->second->mailbox.authorizes(recipient))
      throw std::logic_error("stale/foreign actor destination");
    if (!it->second->accepting)
      throw std::logic_error("actor ingress is closed");
    it->second->mailbox.send(recipient, message);
    ready(*it->second);
  }

  // Trusted host opt-in: four fixed maintenance registrations, one slot
  // examination and at most one fixed-size copy per driver invocation.
  // Store ownership is retained by the scheduler; no borrowed reader
  // ticket or arbitrary callback crosses a dispatch boundary.
  static constexpr std::size_t metadata_maintenance_capacity=4;
  template<class T,std::size_t N>
  void set_metadata_maintenance(std::size_t slot,
      std::shared_ptr<oreslang::OwnedVersionedLeftRightSnapshotV1<T,N>> store) {
    require_owner(); require_outside_dispatch();
    if(slot>=metadata_maintenance_capacity || !store)
      throw std::invalid_argument("invalid metadata maintenance registration");
    dispatch_.run([&]{
      auto& entry=maintenance_[slot];
      if(entry.store)throw std::logic_error("metadata maintenance slot occupied");
      entry.store=std::move(store);
      entry.step=[](void* p) noexcept {
        using Store=oreslang::OwnedVersionedLeftRightSnapshotV1<T,N>;
        (void)static_cast<Store*>(p)->try_step_budgeted(1);
      };
    });
  }
  void clear_metadata_maintenance(std::size_t slot) {
    require_owner(); require_outside_dispatch();
    if(slot>=metadata_maintenance_capacity)
      throw std::invalid_argument("invalid metadata maintenance slot");
    dispatch_.run([&]{maintenance_[slot]={};});
  }
  // Separate host dispatch maintenance allowance, not actor lifetime fuel.
  // run_one() continues to report actor work only. An idle driver that wants
  // repair progress must keep polling; this does not create a wake source.
  // Processes one ready actor exactly once; one message per turn even if
  // other mail is queued. A suspended task retains stack-local state.
  bool run_one() {
    require_owner();
    require_outside_dispatch();
    return dispatch_.run([&]{ service_metadata_maintenance(); return run_one_inside_gate(); });
  }

 private:
  bool run_one_inside_gate() {
    while (ready_count_ != 0) {
      const auto id = runnable_[ready_head_];
      runnable_[ready_head_] = 0;
      ready_head_ = (ready_head_ + 1) % actor_limit_;
      --ready_count_;
      auto it = live_.find(id);
      if (it == live_.end()) continue;
      Actor& actor = *it->second;
      actor.queued = false;
      try {
        if (!actor.started) {
          actor.started = true;
          (void)actor.stack.start_task([&actor](ActorStackDomain& domain) {
            std::uint64_t processed = 0; // lives on the guarded actor stack
            while (!actor.stopping) {
              auto outcome = actor.mailbox.poll_delivery(actor.mailbox.ref());
              if (auto* message = std::get_if<Mailbox::Delivery>(&outcome)) {
                // The receipt lives on the resumable stack. Handler-local
                // destructors run before this catch/ACK, even on cancellation.
                // Trusted handlers must not retain the borrowed span beyond
                // their invocation or start unfenced external operations.
                actor.in_handler=true;
                if constexpr (CoverageCapacity != 0)
                  Coverage::template hit<coverage_v1::Event::Enter>(actor.coverage_bank);
                try {
                  actor.handler(domain, message->value(), processed);
                } catch (...) {
                  if (!message->acknowledge_released()) std::terminate();
                  actor.in_handler=false;
                  throw;
                }
                if (!message->acknowledge_released()) std::terminate();
                if constexpr (CoverageCapacity != 0)
                  Coverage::template hit<coverage_v1::Event::Return>(actor.coverage_bank);
                actor.in_handler=false;
                ++processed;
              }
              // A graceful close drains all previously accepted messages.
              // Immediate STOP instead seals and erases ingress. Keep both
              // transitions separate so accepted DATA is never ambiguously
              // committed or discarded.
              if (actor.stopping ||
                  (actor.draining && actor.mailbox.queued() == 0)) return;
              // Cooperative task yields after at most one mailbox item.
              domain.yield();
            }
          });
        } else {
          (void)actor.stack.resume_task();
        }
      } catch (const ActorStackDomain::Cancelled&) {
        if constexpr (CoverageCapacity != 0)
          Coverage::template hit<coverage_v1::Event::Cancel>(actor.coverage_bank);
        if (!actor.stopping) {
          retire_actor(it);
          throw;
        }
      } catch (...) {
        actor.mailbox.close();
        if (actor.stack.task_state() == ActorStackDomain::TaskState::Suspended ||
            actor.stack.task_state() == ActorStackDomain::TaskState::Running)
          std::terminate(); // Cannot release a live native continuation.
        if constexpr (CoverageCapacity != 0) {
          Coverage::template hit<coverage_v1::Event::Fault>(actor.coverage_bank);
          // A host fault while STOP is unwinding cannot establish that all
          // cleanup succeeded. Still retire siblings and retain diagnostics,
          // but never qualify this coverage session as complete.
          if (actor.stopping) coverage_.invalidate();
        }
        retire_actor(it);
        throw;
      }
      if (actor.stack.task_state() == ActorStackDomain::TaskState::Finished) {
        retire_actor(it);
      } else if (actor.stopping || actor.draining || actor.in_handler || actor.mailbox.queued() != 0) {
        ready(actor);
      }
      return true;
    }
    return false;
  }

 public:
  // Explicit trusted-host driver. Alternate nonempty sources; never park
  // while an actor turn is runnable. Completion callbacks may send mail but
  // may not recursively dispatch, wait, spawn or publish lifecycle coverage.
  // A callback exception consumes its completion and releases pump credit.
  // Pump drain is not actor shutdown or external producer retirement.
  enum class DispatchResult { Actor, Completion, Idle, PumpDrained };
  template<std::size_t N, std::uint64_t G, class F>
  DispatchResult run_one_or_completion(
      oreslang::runtime::OwnerCompletionPump<N,G>& pump,
      std::chrono::milliseconds timeout, F&& consume) {
    require_owner(); require_outside_dispatch();
    dispatch_.validate_wait(timeout);
    return dispatch_.run([&]{ return run_completion_inside_gate(pump,timeout,std::forward<F>(consume)); });
  }

 private:
  template<std::size_t N, std::uint64_t G, class F>
  DispatchResult run_completion_inside_gate(
      oreslang::runtime::OwnerCompletionPump<N,G>& pump,
      std::chrono::milliseconds timeout, F&& consume) {
    if (!pump.can_dispatch_here()) throw std::logic_error("completion pump owner or dispatch unavailable");
    if (timeout.count() < 0) throw std::invalid_argument("negative completion wait");
    service_metadata_maintenance();
    using Pump=oreslang::runtime::OwnerCompletionPump<N,G>;
    using Result=typename Pump::Result;
    auto poll = [&](std::chrono::milliseconds delay) {
      auto result=pump.run_one(delay,[&](std::uint64_t value) {
        struct Exit { bool& active; ~Exit(){active=false;} };
        completion_dispatch_active_=true;
        Exit exit{completion_dispatch_active_};
        prefer_completion_=false;
        std::forward<F>(consume)(value);
      });
      if(result==Result::foreign || result==Result::busy)
        throw std::logic_error("completion pump owner or dispatch unavailable");
      return result;
    };
    auto actor_turn = [&] {
      if (ready_count_==0) return false;
      prefer_completion_=true;
      return run_one_inside_gate();
    };
    if(!prefer_completion_ && actor_turn()) return DispatchResult::Actor;
    auto result=poll(std::chrono::milliseconds(0));
    if(result==Result::ran) return DispatchResult::Completion;
    if(actor_turn()) return DispatchResult::Actor;
    if(result==Result::drained) return DispatchResult::PumpDrained;
    result=poll(timeout);
    if(result==Result::ran) return DispatchResult::Completion;
    if(result==Result::drained) return DispatchResult::PumpDrained;
    return DispatchResult::Idle;
  }

 public:
  std::size_t run_ready(std::size_t max_turns) {
    require_owner();
    if (max_turns == 0) throw std::invalid_argument("zero-turn scheduler budget");
    std::size_t turns = 0;
    while (turns < max_turns && run_one()) ++turns;
    return turns;
  }

  // GRACEFUL CLOSE rejects new DATA, preserves messages already accepted,
  // and retires after the last FIFO item has executed. STOP has different
  // semantics and may override a graceful close. Both use the same actor
  // incarnation, avoiding an independent mailbox / actor-handle design.
  void close_actor(std::uint64_t id) {
    require_owner();
    auto it = live_.find(id);
    if (it == live_.end() || it->second->stopping)
      throw std::logic_error("stale actor graceful close");
    Actor& actor = *it->second;
    if (actor.draining) return;
    actor.accepting = false;
    actor.draining = true;
    actor.mailbox.close_graceful();
    ready(actor);
  }

  // Immediate STOP revokes ingress and erases pending mailbox bytes.
  // Suspended continuations cooperatively unwind before memory retirement.
  void stop_actor(std::uint64_t id) {
    require_owner();
    auto it = live_.find(id);
    if (it == live_.end()) throw std::logic_error("stale actor stop");
    Actor& actor = *it->second;
    actor.accepting = false;
    actor.stopping = true;
    actor.mailbox.close();
    if (!actor.started) {
      retire_actor(it);
    } else if (actor.stack.task_state() == ActorStackDomain::TaskState::Suspended) {
      actor.stack.request_cancel();
      ready(actor);
    } else if (actor.stack.task_state() == ActorStackDomain::TaskState::Running) {
      // Self-STOP must also latch cancellation before the handler can yield.
      actor.stack.request_cancel();
    }
  }

  void stop_all() {
    require_owner();
    require_outside_dispatch();
    dispatch_.run([&]{ stop_all_inside_gate(); });
  }

 private:
  void stop_all_inside_gate() {
    // No temporary ID allocation during shutdown. Advance before STOP,
    // which may erase an actor that has never started.
    const std::size_t budget = live_.size()*2+1;
    for(auto it=live_.begin();it!=live_.end();) {
      const auto id=(it++)->first;
      stop_actor(id);
    }
    // Faults are reported after sibling quiescence, rather than abandoning
    // their suspended stacks. Native callbacks remain cooperative/trusted.
    std::exception_ptr first_fault;
    for(std::size_t i=0;i<budget && !live_.empty();++i) {
      try { if(!run_one_inside_gate()) break; }
      catch(...) { if(!first_fault) first_fault=std::current_exception(); }
    }
    if (!live_.empty()) throw std::logic_error("actors did not quiesce");
    if(first_fault) std::rethrow_exception(first_fault);
  }

 public:
  // Explicit terminal detach; stop_all alone does not forbid future spawn.
  // External completion pumps are not enrolled by this method.
  void retire_shared_space() {
    require_owner(); require_outside_dispatch();
    if (!live_.empty() || ready_count_ != 0)
      throw std::logic_error("shared space scheduler not quiescent");
    for(const auto& entry:maintenance_)
      if(entry.store)throw std::logic_error("metadata maintenance still registered");
    dispatch_.retire_participant();
  }

  std::size_t live_actors() const { require_owner(); return live_.size(); }
  std::size_t queued_turns() const { require_owner(); return ready_count_; }

 private:
  struct Actor {
    Actor(std::uint64_t id, std::size_t stack_bytes, std::size_t heap_bytes,
          std::size_t max_messages, std::size_t max_bytes, Handler callback,
          std::optional<std::uint64_t> lifetime_fuel, ActorMemoryAggregateBudgetV1& aggregate)
      : id(id), stack(id,stack_bytes,heap_bytes,lifetime_fuel,aggregate),
        mailbox(id,max_messages,max_bytes), handler(std::move(callback)) {}
    std::uint64_t id;
    ActorStackDomain stack;
    Mailbox mailbox;
    Handler handler;
    bool queued=false, started=false, stopping=false, in_handler=false;
    bool accepting=true, draining=false;
    [[no_unique_address]] typename Coverage::Bank coverage_bank{};
  };
  const CarrierLifetimeIdentity owner_;
  oreslang::runtime::SharedSpaceDispatch dispatch_;
  const std::size_t actor_limit_;
  // Must outlive the scheduler; default is the process ledger (charge once).
  ActorMemoryAggregateBudgetV1& aggregate_;
  [[no_unique_address]] Coverage coverage_;
  std::map<std::uint64_t, std::unique_ptr<Actor>> live_;
  std::uint64_t last_admitted_id_=0;
  std::vector<std::uint64_t> runnable_;
  std::size_t ready_head_ = 0, ready_count_ = 0;
  bool prefer_completion_=true, completion_dispatch_active_=false;
  struct MaintenanceEntry { std::shared_ptr<void> store; void(*step)(void*) noexcept=nullptr; };
  std::array<MaintenanceEntry,metadata_maintenance_capacity> maintenance_{};
  std::size_t maintenance_cursor_=0;
  void service_metadata_maintenance() noexcept {
    for(std::size_t n=0;n<metadata_maintenance_capacity;++n){
      const auto i=maintenance_cursor_;
      maintenance_cursor_=(i+1)%metadata_maintenance_capacity;
      auto& entry=maintenance_[i];
      if(entry.store){entry.step(entry.store.get());return;}
    }
  }

  void retire_actor(typename decltype(live_)::iterator it) {
    Actor& actor = *it->second;
    actor.mailbox.close();
    // stop rejects a running/suspended continuation. Counters live in Actor,
    // not its scrubbed stack. Only after successful stop publish the receipt,
    // and only then erase the actor/bank. A failed stop cannot qualify.
    if (!actor.mailbox.ready_for_physical_retirement())
      throw std::logic_error("actor retirement blocked by physical mailbox debt");
    actor.stack.stop();
    purge_ready(actor.id);
    if constexpr (CoverageCapacity != 0) coverage_.retire(actor.id, actor.coverage_bank);
    live_.erase(it);
  }

  void require_owner() const {
    if (!owner_.matches_current())
      throw std::logic_error("scheduler carrier thread migration forbidden");
  }
  void require_outside_dispatch() const {
    if (completion_dispatch_active_ || ActorStackDomain::inside_actor_turn())
      throw std::logic_error("nested actor scheduler dispatch forbidden");
  }
  void ready(Actor& actor) {
    if (actor.queued) return;
    if (ready_count_ >= actor_limit_)
      throw std::logic_error("bounded scheduler ready queue exhausted");
    runnable_[(ready_head_ + ready_count_) % actor_limit_] = actor.id;
    ++ready_count_;
    actor.queued=true;
  }
  void purge_ready(std::uint64_t id) noexcept {
    // A stopped, never-started actor must not occupy a wakeup slot forever.
    std::size_t kept=0;
    for (std::size_t i=0;i<ready_count_;++i) {
      const auto value=runnable_[(ready_head_+i)%actor_limit_];
      if (value != id) {
        runnable_[(ready_head_+kept)%actor_limit_] = value;
        ++kept;
      }
    }
    ready_count_=kept;
  }
};
using ActorCooperativeScheduler = BasicActorCooperativeScheduler<0>;
template<std::size_t Capacity>
using CoverageActorCooperativeScheduler = BasicActorCooperativeScheduler<Capacity>;
} // namespace oresforge::runtime
