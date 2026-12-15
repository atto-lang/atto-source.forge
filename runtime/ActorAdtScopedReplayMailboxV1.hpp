#pragma once
#include "runtime/ActorAdtMailboxV1.hpp"
#include <set>
#include <tuple>

// Trusted-host adapter: exclusive ownership of the actual FIFO, no guest or
// scheduler authority. Logical identity issuance must be authenticated upstream.
namespace oresforge::runtime {
class ActorAdtScopedReplayMailboxV1 final {
public:
  using Box=ActorAdtMailboxV1;
  using Value=Box::Value;
  using Status=Box::PollStatus;
  using Outcome=Box::PollOutcome;
  struct Id {
    std::uint64_t sender,sender_incarnation,sequence,receiver,receiver_incarnation;
    auto fields() const noexcept { return std::tie(sender,sender_incarnation,sequence,receiver,receiver_incarnation); }
    bool operator==(const Id& other) const noexcept {return fields()==other.fields();}
    bool operator<(const Id& other) const noexcept {return fields()<other.fields();}
  };
  struct Message {
    Id id; Value value;
    bool operator==(const Message& other) const {return id==other.id&&value==other.value;}
  };
  using Head=std::variant<Message,Status>;
  ActorAdtScopedReplayMailboxV1(std::uint64_t id,std::size_t slots,std::size_t bytes,std::size_t budget)
      :box_(id,slots,bytes),scope_(box_.ref()),slots_(slots),budget_(budget) {
    if(!budget||budget>65536)throw std::invalid_argument("identity budget");
    live_.reserve(slots);
  }
  bool try_send(const Id& id,const Value& value) {
    std::lock_guard<std::mutex> guard(lock_);
    if(closed_||!id.sender||!id.sender_incarnation||!id.sequence||
       id.receiver!=scope_.id||id.receiver_incarnation!=scope_.generation||seen_.count(id))
      throw std::logic_error("identity or closed");
    if(seen_.size()>=budget_)throw std::logic_error("identity budget");
    if(live_.size()>=slots_)return false;
    // Stage all allocations before physical admission. Only this adapter can
    // reach the underlying queue; successful admission defines FIFO mapping.
    Message staged{id,value};
    auto inserted=seen_.insert(id);
    try {
      if(!box_.try_send(scope_,value)){seen_.erase(inserted.first);return false;}
      live_.push_back(std::move(staged));
    }catch(...){seen_.erase(inserted.first);throw;}
    return true;
  }
  Head replay_head() const {
    std::lock_guard<std::mutex> guard(lock_);return head_locked();
  }
  std::optional<Outcome> replay_poll(const Head& expected) {
    std::lock_guard<std::mutex> guard(lock_);
    if(!(head_locked()==expected))return std::nullopt;
    try {
      auto out=box_.poll(scope_);
      if(auto* value=std::get_if<Value>(&out)){
        if(live_.empty()||!(*value==live_.front().value))throw std::logic_error("mapping mismatch");
        live_.erase(live_.begin());
      }else if(!live_.empty()||!std::holds_alternative<Status>(expected)||
               std::get<Status>(out)!=std::get<Status>(expected))throw std::logic_error("status mismatch");
      return out;
    }catch(...){box_.abort();live_.clear();closed_=true;throw;}
  }
  std::size_t queued() const {std::lock_guard<std::mutex> guard(lock_);return box_.queued();}
  void close_graceful(){std::lock_guard<std::mutex> guard(lock_);box_.close_graceful();closed_=true;}
  std::size_t abort(){std::lock_guard<std::mutex> guard(lock_);auto n=box_.abort();live_.clear();closed_=true;return n;}
  void restart_drained(){
    std::lock_guard<std::mutex> guard(lock_);
    scope_=box_.restart_drained();seen_.clear();closed_=false;
  }
private:
  static_assert(std::is_nothrow_move_constructible_v<Message>);
  static_assert(std::is_nothrow_move_assignable_v<Message>);
  Head head_locked() const {
    if(box_.queued()!=live_.size())throw std::logic_error("mapping count mismatch");
    if(!live_.empty())return live_.front();
    return closed_?Status::Closed:Status::OpenEmpty;
  }
  Box box_;
  ActorRef scope_;
  const std::size_t slots_,budget_;
  mutable std::mutex lock_;
  std::set<Id> seen_;
  std::vector<Message> live_;
  bool closed_=false;
};
}
