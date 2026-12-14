#include "runtime/actor.hpp"
#include <limits>
#include <stdexcept>
#include <utility>
#include <memory>
#include <deque>
#include <vector>
namespace oresforge::runtime {
struct CapabilityToken final {}; // unique per mailbox incarnation
namespace {
// Only pending mailbox-owned copies may be wiped. Already-delivered values
// belong to the receiver. Volatile byte stores prevent dead-store elimination
// when queue entries are released immediately afterward.
void discard_queued(std::deque<std::vector<std::uint8_t>>& queue) noexcept {
  for (auto& payload : queue) {
    volatile std::uint8_t* bytes = payload.data();
    for (std::size_t i = 0; i < payload.size(); ++i) bytes[i] = 0;
  }
  queue.clear();
}
} // namespace
// Clean pending mailbox-owned data on destruction, not just explicit close.
// As with any C++ object, destruction requires all users to have stopped.
Mailbox::~Mailbox() noexcept { discard_queued(queue_); }
Mailbox::Mailbox(std::uint64_t id,std::size_t capacity,std::size_t bytes,
                 TenantIsolationMode isolation,bool untrusted,MailboxByteCharge byte_charge):
    id_(id),capacity_(capacity),byte_capacity_(bytes),byte_charge_(byte_charge) {
  // Check requested physical/security boundary before creating any actor
  // authority. The stage-0 Forge mailbox is trusted-in-process only.
  require_tenant_isolation(isolation, untrusted);
  // Reject invalid admission budgets before allocating a capability.
  if (id==0 || capacity==0 || capacity>kMaxMailboxMessages ||
      bytes==0 || bytes>kMaxMailboxBytes)
    throw std::invalid_argument("invalid or unbounded mailbox capacity");
  receipts_=std::make_shared<ReceiptState>();
  authority_=std::make_shared<CapabilityToken>();
}
ActorRef Mailbox::ref() const {
  std::scoped_lock lock(receipts_->mutex);
  return ActorRef{id_,generation_,authority_};
}
bool Mailbox::authorizes(const ActorRef& owner) const {
  std::scoped_lock lock(receipts_->mutex);
  return !closed_ && owner.id==id_ && owner.generation==generation_ &&
         owner.authority_==authority_;
}
std::unique_lock<std::mutex> Mailbox::lock_authorized(
    const ActorRef& owner, const ActorRef& caller) const {
  std::unique_lock<std::mutex> lock(receipts_->mutex);
  if (closed_ || owner.id!=id_ || owner.generation!=generation_ ||
      owner.authority_!=authority_ ||
      caller.id!=id_ || caller.generation!=generation_ ||
      caller.authority_!=authority_)
    throw std::runtime_error("stale or foreign actor memory operation");
  return lock;
}
bool Mailbox::try_send(ActorRef destination,std::span<const std::uint8_t> payload) {
  std::scoped_lock lock(receipts_->mutex);
  // Capability denial is not ordinary backpressure. Always authorize first
  // so a foreign or retired sender learns nothing about queue capacity.
  if (closed_ || destination.id!=id_ || destination.generation!=generation_ ||
      destination.authority_!=authority_)
    throw std::runtime_error("closed or stale actor");
  const auto charged=charge(payload.size());
  if (payload.size()>kMaxMessageBytes ||
      queue_.size()+receipts_->count>=capacity_ ||
      queued_bytes_+receipts_->bytes>byte_capacity_ ||
      charged>byte_capacity_-queued_bytes_-receipts_->bytes)
    return false;
  // A zero-length message still consumes a record slot.
  if (payload.empty()) queue_.emplace_back();
  else queue_.emplace_back(payload.begin(),payload.end());
  queued_bytes_+=charged;
  return true;
}
void Mailbox::send(ActorRef destination,std::span<const std::uint8_t> payload) {
  if (try_send(destination,payload)) return;
  // Preserve legacy typed failures for existing native producers.
  if (payload.size()>kMaxMessageBytes)
    throw std::length_error("message size limit");
  throw std::length_error("mailbox capacity");
}
std::optional<std::vector<std::uint8_t>> Mailbox::receive() {
  std::scoped_lock lock(receipts_->mutex);
  if (queue_.empty()) return std::nullopt;
  auto value=std::move(queue_.front());
  queued_bytes_-=charge(value.size());
  queue_.pop_front();
  return value;
}
Mailbox::PollOutcome Mailbox::poll(const ActorRef& expected) {
  std::scoped_lock lock(receipts_->mutex);
  if (expected.id!=id_ || expected.generation!=generation_ ||
      expected.authority_!=authority_) return PollStatus::Stale;
  if (queue_.empty()) return closed_ ? PollStatus::Closed : PollStatus::OpenEmpty;
  auto value=std::move(queue_.front());
  queued_bytes_-=charge(value.size());
  queue_.pop_front();
  return value;
}
const std::vector<std::uint8_t>& Mailbox::Delivery::value() const {
  if (!state_) throw std::logic_error("released or moved mailbox delivery");
  return payload_;
}
bool Mailbox::Delivery::acknowledge_released() {
  if (!state_) return false;
  const auto bytes = charge_;
  // Free the receiver's backing storage before releasing the accounting debt.
  std::vector<std::uint8_t>().swap(payload_);
  auto state = std::move(state_);
  std::scoped_lock lock(state->mutex);
  if (!state->count || state->bytes < bytes) std::terminate();
  --state->count;
  state->bytes -= bytes;
  return true;
}
Mailbox::DeliveryOutcome Mailbox::poll_delivery(const ActorRef& expected) {
  std::scoped_lock lock(receipts_->mutex);
  if (expected.id!=id_ || expected.generation!=generation_ ||
      expected.authority_!=authority_) return PollStatus::Stale;
  if (queue_.empty()) return closed_ ? PollStatus::Closed : PollStatus::OpenEmpty;
  auto value=std::move(queue_.front());
  const auto bytes=charge(value.size());
  queued_bytes_-=bytes;
  queue_.pop_front();
  ++receipts_->count;
  receipts_->bytes+=bytes;
  return Delivery(receipts_, std::move(value), bytes);
}
std::size_t Mailbox::outstanding_deliveries() const {
  std::scoped_lock lock(receipts_->mutex);
  return receipts_->count;
}
std::size_t Mailbox::outstanding_delivery_bytes() const {
  std::scoped_lock lock(receipts_->mutex);
  return receipts_->bytes;
}
bool Mailbox::ready_for_physical_retirement() const {
  std::scoped_lock lock(receipts_->mutex);
  return closed_ && queue_.empty() && receipts_->count==0;
}
void Mailbox::close_graceful() {
  std::scoped_lock lock(receipts_->mutex);
  closed_=true;
}
std::size_t Mailbox::abort() {
  std::scoped_lock lock(receipts_->mutex);
  closed_=true;
  const auto discarded=queue_.size();
  discard_queued(queue_);
  queued_bytes_=0;
  return discarded;
}
void Mailbox::close() { (void)abort(); }
ActorRef Mailbox::restart_drained() {
  std::scoped_lock lock(receipts_->mutex);
  if (!closed_ || !queue_.empty())
    throw std::logic_error("restart requires closed and drained mailbox");
  return restart_locked();
}
ActorRef Mailbox::restart() {
  std::scoped_lock lock(receipts_->mutex);
  return restart_locked();
}
ActorRef Mailbox::restart_locked() {
  if (receipts_->count) throw std::logic_error("restart requires physical delivery acknowledgement");
  if (generation_==std::numeric_limits<std::uint64_t>::max())
    throw std::overflow_error("generation exhausted");
  // Allocate first: allocation failure leaves the old incarnation untouched.
  auto fresh=std::make_shared<CapabilityToken>();
  ++generation_;
  authority_=std::move(fresh);
  closed_=false;
  discard_queued(queue_);
  queued_bytes_=0;
  return ActorRef{id_,generation_,authority_};
}
std::size_t Mailbox::queued() const {
  std::scoped_lock lock(receipts_->mutex);
  return queue_.size();
}
}
