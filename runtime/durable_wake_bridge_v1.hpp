#pragma once
// Trusted host hints only; never a guest capability or an activation lease.
#include "runtime/durable_command_inbox_v1.hpp"
#include <array>
#include <atomic>
#include <limits>
#include <string_view>

namespace oresforge::runtime::durable {
struct WakeKeyV1 {
  std::array<char,128> tenant{},actor{},slot{};
  bool operator==(const WakeKeyV1&) const = default;
  static std::optional<WakeKeyV1> make(std::string_view t,std::string_view a,std::string_view s){
    WakeKeyV1 k;
    auto copy=[](std::string_view in,auto& out){
      if(in.empty()||in.size()>out.size())return false;
      for(unsigned char c:in)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'))return false;
      std::copy(in.begin(),in.end(),out.begin());return true;
    };
    if(!copy(t,k.tenant)||!copy(a,k.actor)||!copy(s,k.slot))return std::nullopt;
    return k;
  }
  Identity identity() const {
    auto str=[](const auto& a){return std::string(a.begin(),std::find(a.begin(),a.end(),'\0'));};
    return {str(tenant),str(actor),str(slot)}; // storage worker only
  }
};
// Fixed resident slots; a ready ring gives FIFO among queued identities.
// Every public operation makes one try-lock attempt, never waits or calls I/O.
// Bridge lifetime must outlive all users and outstanding tickets.
template<std::size_t N,std::uint64_t MaxTicket=std::numeric_limits<std::uint64_t>::max()>
class DurableWakeBridgeV1 final {
  static_assert(N>0&&N<=4096&&MaxTicket>0);
 public:
  enum class Status { Accepted, Coalesced, Busy, Full, Empty, Stale, Exhausted, Invalid };
  struct Ticket { const DurableWakeBridgeV1* owner; std::size_t slot; std::uint64_t serial; WakeKeyV1 key; };
  struct Taken { Status status; std::optional<Ticket> ticket; };
 private:
  struct Entry { WakeKeyV1 key{}; unsigned phase=0; bool dirty=false; std::uint64_t serial=0; };
  std::array<Entry,N> slots_{};
  std::array<std::size_t,N> ready_{};
  std::size_t head_=0,count_=0,reserved_=0; // queued tickets plus dirty in-flight retries
  std::uint64_t issued_=0;
  std::atomic_flag lock_{};
  struct Guard {
    std::atomic_flag& lock; bool held;
    explicit Guard(std::atomic_flag& l):lock(l),held(!l.test_and_set(std::memory_order_acquire)){}
    ~Guard(){if(held)lock.clear(std::memory_order_release);}
  };
  void push(std::size_t i){ready_[(head_+count_)%N]=i;++count_;}
 public:
  Status offer(std::string_view t,std::string_view a,std::string_view s){
    const auto key=WakeKeyV1::make(t,a,s);if(!key)return Status::Invalid;
    Guard g(lock_);if(!g.held)return Status::Busy;
    std::size_t free=N;
    for(std::size_t i=0;i<N;++i){
      auto& e=slots_[i];
      if(e.phase==0){if(free==N)free=i;}
      else if(e.key==*key){
        if(e.phase==2&&!e.dirty){
          if(MaxTicket-issued_<=reserved_)return Status::Exhausted;
          e.dirty=true;++reserved_;
        }
        return Status::Coalesced;
      }
    }
    if(MaxTicket-issued_<=reserved_)return Status::Exhausted;
    if(free==N)return Status::Full;
    slots_[free]=Entry{*key,1,false,0};++reserved_;push(free);return Status::Accepted;
  }
  Taken take(){
    Guard g(lock_);if(!g.held)return {Status::Busy,std::nullopt};
    if(count_==0)return {Status::Empty,std::nullopt};
    if(issued_==MaxTicket)return {Status::Exhausted,std::nullopt};
    const auto i=ready_[head_];head_=(head_+1)%N;--count_;--reserved_;
    auto& e=slots_[i];e.phase=2;e.dirty=false;e.serial=++issued_;
    return {Status::Accepted,Ticket{this,i,e.serial,e.key}};
  }
  Status finish(const Ticket& t,bool retry){
    Guard g(lock_);if(!g.held)return Status::Busy;
    if(t.owner!=this||t.slot>=N)return Status::Stale;
    auto& e=slots_[t.slot];
    if(e.phase!=2||e.serial!=t.serial||!(e.key==t.key))return Status::Stale;
    if(retry||e.dirty){
      // A previously accepted dirty hint already owns a future ticket.
      // An explicit retry without reservation may fail closed at exhaustion.
      // Retire the volatile hint; the durable record remains for a new scan.
      if(!e.dirty){
        if(MaxTicket-issued_<=reserved_){e=Entry{};return Status::Exhausted;}
        ++reserved_;
      }
      e.phase=1;e.dirty=false;push(t.slot);
    }else e=Entry{};
    return Status::Accepted;
  }
};
// Storage-worker-owned cursor/page. Never call step on a scheduler carrier.
// Keep the exact rejected item on Busy/Full; a completed page advances only
// once all its hints have been accepted. No callback runs under a DB lock.
template<std::size_t N>
class DurableWakeScanV1 final {
  using Store=SqliteCommandInbox;
  std::optional<Store::TimerCursor> cursor_;
  std::optional<Store::TimerPage> page_;
  std::size_t offset_=0;
 public:
  enum class Progress { Page, Sweep, Backpressure, Exhausted };
  Progress step(Store& store,DurableWakeBridgeV1<N>& bridge,std::uint64_t trusted_now,unsigned page_limit){
    using S=typename DurableWakeBridgeV1<N>::Status;
    if(!page_){page_=store.scan_live_timers(trusted_now,cursor_,page_limit);offset_=0;}
    while(offset_<page_->ready.size()){
      const auto& id=page_->ready[offset_].cursor.identity;
      const auto result=bridge.offer(id.tenant,id.actor,id.slot);
      if(result==S::Busy||result==S::Full)return Progress::Backpressure;
      if(result==S::Exhausted)return Progress::Exhausted;
      if(result!=S::Accepted&&result!=S::Coalesced)throw std::runtime_error("INVALID_WAKE_HINT");
      ++offset_;
    }
    const bool end=page_->end;cursor_=std::move(page_->next);page_.reset();offset_=0;
    return end?Progress::Sweep:Progress::Page;
  }
};
} // namespace oresforge::runtime::durable
