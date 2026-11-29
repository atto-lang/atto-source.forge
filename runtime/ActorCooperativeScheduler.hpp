#pragma once
// Single-thread carrier scheduler over existing capability-checked Mailbox.
// Native trusted-host callbacks only; not a compiled guest actor scheduler.
// No promise of timer preemption, worker migration, sandboxing or RT allocation.
#include "runtime/ActorStackDomain.hpp"
#include "runtime/actor.hpp"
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
class ActorCooperativeScheduler final {
 public:
  using Handler = std::function<void(ActorStackDomain&, std::span<const std::uint8_t>,
                                     std::uint64_t&)>;
  explicit ActorCooperativeScheduler(
      std::size_t actor_limit = 1024,
      ActorSchedulingPolicyV1 policy = {})
      : owner_(std::this_thread::get_id()), actor_limit_(actor_limit) {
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
  }
  ActorCooperativeScheduler(const ActorCooperativeScheduler&) = delete;
  ActorCooperativeScheduler& operator=(const ActorCooperativeScheduler&) = delete;

  // Strictly increasing positive host IDs; no retired-ID tombstones.
  // Failed construction never consumes an ID; exhaustion fails closed.
  ActorRef spawn(std::uint64_t id, std::size_t stack_bytes, std::size_t heap_bytes,
                 Handler handler, std::size_t mailbox_messages = 64,
                 std::size_t mailbox_bytes = 64 * 1024,
                 std::optional<std::uint64_t> lifetime_fuel = std::nullopt) {
    require_owner();
    require_outside_dispatch();
    if (!id || !handler || live_.size() >= actor_limit_ || id <= last_admitted_id_)
      throw std::logic_error("actor scheduler admission denied");
    auto entry = std::make_unique<Actor>(id, stack_bytes, heap_bytes,
                                         mailbox_messages, mailbox_bytes,
                                         std::move(handler),lifetime_fuel);
    const auto ref = entry->mailbox.ref();
    // No construction callback runs on the parent's native stack.
    const auto inserted=live_.emplace(id,std::move(entry));
    if (!inserted.second) throw std::logic_error("duplicate actor identity");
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

  // Processes one ready actor exactly once; one message per turn even if
  // other mail is queued. A suspended task retains stack-local state.
  bool run_one() {
    require_owner();
    require_outside_dispatch();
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
              auto message = actor.mailbox.receive();
              if (message) {
                actor.in_handler=true;
                actor.handler(domain, *message, processed);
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
        if (!actor.stopping) {
          actor.mailbox.close();
          actor.stack.stop();
          purge_ready(actor.id);
          live_.erase(it);
          throw;
        }
      } catch (...) {
        actor.mailbox.close();
        if (actor.stack.task_state() == ActorStackDomain::TaskState::Suspended ||
            actor.stack.task_state() == ActorStackDomain::TaskState::Running)
          std::terminate(); // Cannot release a live native continuation.
        actor.stack.stop();
        purge_ready(actor.id);
        live_.erase(it);
        throw;
      }
      if (actor.stack.task_state() == ActorStackDomain::TaskState::Finished) {
        actor.mailbox.close();
        actor.stack.stop();
        purge_ready(actor.id);
        live_.erase(it);
      } else if (actor.stopping || actor.draining || actor.in_handler || actor.mailbox.queued() != 0) {
        ready(actor);
      }
      return true;
    }
    return false;
  }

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
      purge_ready(id);
      actor.stack.stop();
      live_.erase(it);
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
      try { if(!run_one()) break; }
      catch(...) { if(!first_fault) first_fault=std::current_exception(); }
    }
    if (!live_.empty()) throw std::logic_error("actors did not quiesce");
    if(first_fault) std::rethrow_exception(first_fault);
  }

  std::size_t live_actors() const { require_owner(); return live_.size(); }
  std::size_t queued_turns() const { require_owner(); return ready_count_; }

 private:
  struct Actor {
    Actor(std::uint64_t id, std::size_t stack_bytes, std::size_t heap_bytes,
          std::size_t max_messages, std::size_t max_bytes, Handler callback,
          std::optional<std::uint64_t> lifetime_fuel)
      : id(id), stack(id,stack_bytes,heap_bytes,lifetime_fuel),
        mailbox(id,max_messages,max_bytes), handler(std::move(callback)) {}
    std::uint64_t id;
    ActorStackDomain stack;
    Mailbox mailbox;
    Handler handler;
    bool queued=false, started=false, stopping=false, in_handler=false;
    bool accepting=true, draining=false;
  };
  const std::thread::id owner_;
  const std::size_t actor_limit_;
  std::map<std::uint64_t, std::unique_ptr<Actor>> live_;
  std::uint64_t last_admitted_id_=0;
  std::vector<std::uint64_t> runnable_;
  std::size_t ready_head_ = 0, ready_count_ = 0;

  void require_owner() const {
    if (std::this_thread::get_id() != owner_)
      throw std::logic_error("scheduler carrier thread migration forbidden");
  }
  static void require_outside_dispatch() {
    if (ActorStackDomain::inside_actor_turn())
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
} // namespace oresforge::runtime
