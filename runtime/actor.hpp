#pragma once
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <memory>
#include <span>
#include <vector>
#include <variant>
#include <utility>
#include "runtime/TenantIsolationAdmission.hpp"
namespace oresforge::runtime {
inline constexpr std::size_t kMaxMessageBytes=1024*1024;
inline constexpr std::size_t kMaxMailboxMessages=4096;
inline constexpr std::size_t kMaxMailboxBytes=16*kMaxMessageBytes;
struct CapabilityToken; // Opaque, local-only authority; never serialize it.
class Mailbox;
struct ActorRef {
  std::uint64_t id;
  std::uint64_t generation;
 private:
  std::shared_ptr<const CapabilityToken> authority_;
  ActorRef(std::uint64_t id, std::uint64_t generation,
           std::shared_ptr<const CapabilityToken> authority)
      : id(id), generation(generation), authority_(std::move(authority)) {}
  friend class Mailbox;
};
enum class MailboxByteCharge { PayloadOnly, MinimumOne };
class Mailbox {
  struct ReceiptState;
 public:
  Mailbox(std::uint64_t id,std::size_t capacity=1024,
          std::size_t byte_capacity=4*kMaxMessageBytes,
          TenantIsolationMode isolation=TenantIsolationMode::TrustedInProcess,
          bool untrusted=false,
          MailboxByteCharge byte_charge=MailboxByteCharge::PayloadOnly);
  // No concurrent calls may outlive mailbox destruction.
  ~Mailbox() noexcept;
  Mailbox(const Mailbox&) = delete;
  Mailbox& operator=(const Mailbox&) = delete;
  Mailbox(Mailbox&&) = delete;
  Mailbox& operator=(Mailbox&&) = delete;
  ActorRef ref() const;
  bool authorizes(const ActorRef& owner) const;
  // Hold mailbox-generation authority through a trusted native byte operation.
  // No guest code/callback may run while this lease owns the mailbox mutex.
  [[nodiscard]] std::unique_lock<std::mutex> lock_authorized(
      const ActorRef& owner, const ActorRef& caller) const;
  // Capacity pressure is normal for asynchronous actor producers: return
  // false without admitting DATA. Invalid/retired authority still throws.
  // This is a host-native admission primitive, not guest Result lowering.
  [[nodiscard]] bool try_send(ActorRef,std::span<const std::uint8_t>);
  void send(ActorRef,std::span<const std::uint8_t>);
  enum class PollStatus { OpenEmpty, Closed, Stale };
  using PollOutcome = std::variant<std::vector<std::uint8_t>, PollStatus>;
  // Host-only, generation-pinned dequeue. Not a processing receipt.
  [[nodiscard]] PollOutcome poll(const ActorRef& expected);
  std::optional<std::vector<std::uint8_t>> receive();
  // Opt-in trusted host path: retain capacity through physical completion.
  // Legacy receive/poll still transfer ownership immediately. A receipt is
  // single-owner; callers must fence all borrows/devices before acknowledge.
  class Delivery final {
   public:
    Delivery(Delivery&&) noexcept = default;
    Delivery& operator=(Delivery&&) = delete;
    Delivery(const Delivery&) = delete;
    Delivery& operator=(const Delivery&) = delete;
    ~Delivery() = default; // Dropping without ACK intentionally strands debt.
    const std::vector<std::uint8_t>& value() const;
    bool acknowledge_released();
   private:
    friend class Mailbox;
    Delivery(std::shared_ptr<ReceiptState> state, std::vector<std::uint8_t>&& value, std::size_t charge) noexcept
      : state_(std::move(state)), payload_(std::move(value)), charge_(charge) {}
    std::shared_ptr<ReceiptState> state_;
    std::vector<std::uint8_t> payload_;
    std::size_t charge_;
  };
  using DeliveryOutcome = std::variant<Delivery, PollStatus>;
  [[nodiscard]] DeliveryOutcome poll_delivery(const ActorRef& expected);
  std::size_t outstanding_deliveries() const;
  std::size_t outstanding_delivery_bytes() const;
  bool ready_for_physical_retirement() const;
  // Explicit lifecycle; legacy close/restart retain discard semantics.
  void close_graceful();
  std::size_t abort();
  void close();
  ActorRef restart_drained();
  ActorRef restart();
  std::size_t queued() const;
 private:
  ActorRef restart_locked();
  const std::uint64_t id_;
  const std::size_t capacity_,byte_capacity_;
  const MailboxByteCharge byte_charge_;
  std::size_t charge(std::size_t payload) const noexcept {
    return payload == 0 && byte_charge_ == MailboxByteCharge::MinimumOne ? 1 : payload;
  }
  struct ReceiptState {
    std::mutex mutex;
    std::size_t count = 0, bytes = 0;
  };
  std::shared_ptr<ReceiptState> receipts_;
  std::uint64_t generation_=1;
  std::shared_ptr<const CapabilityToken> authority_;
  std::size_t queued_bytes_=0;
  bool closed_=false;
  std::deque<std::vector<std::uint8_t>> queue_;
};
}
