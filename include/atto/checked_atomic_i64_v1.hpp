#pragma once
// Experimental trusted-host primitive. No guest sharing authority or lowering.
// Fail closed on targets without always-lock-free native i64 atomics.
#include "checked_i64.hpp"
#include <atomic>
namespace atto::forge {
enum class AtomicStatus { ok, invalid_order, overflow, mismatch };
struct AtomicReceipt { AtomicStatus status; i64 observed; };
class CheckedAtomicI64CellV1 {
  static_assert(std::atomic<i64>::is_always_lock_free);
  std::atomic<i64> value_;
  static constexpr auto sc = std::memory_order_seq_cst;
  static constexpr bool rmw_order(int o) noexcept { return o>=0 && o<=4; }
  static constexpr bool cas_order(int s,int f) noexcept {
    return rmw_order(s) && (f==0 || (f==1&&(s==1||s==3||s==4)) || (f==4&&s==4));
  }
  AtomicReceipt checked(i64 d,int o,bool sub) noexcept {
    if(!rmw_order(o)) return {AtomicStatus::invalid_order,0};
    i64 old=value_.load(sc);
    for(;;) {
      const auto next=sub?checked_sub(old,d):checked_add(old,d);
      if(!next) return {AtomicStatus::overflow,0};
      if(value_.compare_exchange_strong(old,*next,sc,sc)) return {AtomicStatus::ok,old};
    }
  }
 public:
  explicit CheckedAtomicI64CellV1(i64 v) noexcept : value_(v) {}
  CheckedAtomicI64CellV1(const CheckedAtomicI64CellV1&)=delete;
  CheckedAtomicI64CellV1& operator=(const CheckedAtomicI64CellV1&)=delete;
  AtomicReceipt load(int o=4) const noexcept {
    if(o!=0&&o!=1&&o!=4) return {AtomicStatus::invalid_order,0};
    return {AtomicStatus::ok,value_.load(sc)};
  }
  AtomicStatus store(i64 v,int o=4) noexcept {
    if(o!=0&&o!=2&&o!=4) return AtomicStatus::invalid_order;
    value_.store(v,sc);return AtomicStatus::ok;
  }
  AtomicReceipt swap(i64 v,int o=4) noexcept {
    if(!rmw_order(o)) return {AtomicStatus::invalid_order,0};
    return {AtomicStatus::ok,value_.exchange(v,sc)};
  }
  AtomicReceipt compare_exchange(i64 expected,i64 desired,int s=4,int f=4) noexcept {
    if(!cas_order(s,f)) return {AtomicStatus::invalid_order,0};
    const bool success=value_.compare_exchange_strong(expected,desired,sc,sc);
    return {success?AtomicStatus::ok:AtomicStatus::mismatch,expected};
  }
  AtomicReceipt fetch_add(i64 d,int o=4) noexcept { return checked(d,o,false); }
  AtomicReceipt fetch_sub(i64 d,int o=4) noexcept { return checked(d,o,true); }
  AtomicReceipt fetch_and(i64 m,int o=4) noexcept {
    if(!rmw_order(o)) return {AtomicStatus::invalid_order,0};
    return {AtomicStatus::ok,value_.fetch_and(m,sc)};
  }
  AtomicReceipt fetch_or(i64 m,int o=4) noexcept {
    if(!rmw_order(o)) return {AtomicStatus::invalid_order,0};
    return {AtomicStatus::ok,value_.fetch_or(m,sc)};
  }
  AtomicReceipt fetch_xor(i64 m,int o=4) noexcept {
    if(!rmw_order(o)) return {AtomicStatus::invalid_order,0};
    return {AtomicStatus::ok,value_.fetch_xor(m,sc)};
  }
};
}
