#include "runtime/actor.hpp"
#include <array>
#include <atomic>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <type_traits>
using namespace oresforge::runtime;
using D=Mailbox::Delivery;
using S=Mailbox::PollStatus;
static void check(bool b) { if(!b) throw std::runtime_error("physical receipt invariant"); }
template<class F> static void denied(F f) {
  bool yes=false; try { f(); } catch(const std::logic_error&) { yes=true; }
  check(yes);
}
int main() {
  static_assert(!std::is_copy_constructible_v<Mailbox> && !std::is_move_constructible_v<Mailbox>);
  static_assert(!std::is_copy_constructible_v<D> && !std::is_move_assignable_v<D>);
  const std::array<std::uint8_t,2> bytes{5,6};
  for(unsigned i=0;i<256;++i) {
    Mailbox m(1,2,2); auto h=m.ref();
    check(m.try_send(h,bytes)); check(m.try_send(h,{}));
    auto d=std::get<D>(m.poll_delivery(h));
    check(m.queued()==1 && m.outstanding_deliveries()==1 && m.outstanding_delivery_bytes()==2);
    check(!m.try_send(h,{}));
    auto e=std::get<D>(m.poll_delivery(h));
    check(!m.try_send(h,{}) && m.outstanding_deliveries()==2);
    auto held=std::move(d); check(!d.acknowledge_released());
    denied([&]{ (void)d.value(); });
    check(held.value().size()==2 && held.value()[0]==5);
    m.close_graceful(); check(!m.ready_for_physical_retirement());
    check(std::get<S>(m.poll_delivery(h))==S::Closed);
    denied([&]{ (void)m.restart(); }); denied([&]{ (void)m.restart_drained(); });
    std::atomic<unsigned> gate{0};
    auto wait=[&]{++gate;while(gate.load()!=2)std::this_thread::yield();};
    bool ack=false; bool early=false;
    std::thread a([&]{wait();ack=held.acknowledge_released();});
    std::thread b([&]{wait();early=m.ready_for_physical_retirement();});
    a.join();b.join();
    check(ack && !early && !held.acknowledge_released());
    denied([&]{(void)held.value();});
    check(m.outstanding_delivery_bytes()==0 && m.outstanding_deliveries()==1);
    denied([&]{(void)m.restart();});
    check(e.acknowledge_released() && m.ready_for_physical_retirement());
    auto fresh=m.restart_drained();
    check(fresh.generation==h.generation+1 && std::get<S>(m.poll_delivery(h))==S::Stale);
    check(m.try_send(fresh,bytes)); auto f=std::get<D>(m.poll_delivery(fresh));
    check(!m.try_send(fresh,bytes)); check(m.try_send(fresh,{}));
    check(m.abort()==1 && !m.ready_for_physical_retirement());
    check(f.value()[1]==6 && f.acknowledge_released() && m.ready_for_physical_retirement());
  }
  {
    Mailbox m(2,1,2);auto h=m.ref();check(m.try_send(h,bytes));
    { auto dropped=std::get<D>(m.poll_delivery(h));check(dropped.value().size()==2); }
    m.close();check(m.outstanding_deliveries()==1 && !m.ready_for_physical_retirement());
    denied([&]{(void)m.restart();});
  }
  {
    std::optional<D> held;
    { Mailbox m(3,1,2);check(m.try_send(m.ref(),bytes));held.emplace(std::get<D>(m.poll_delivery(m.ref()))); }
    check(held->value()[0]==5 && held->acknowledge_released());
  }
  std::cout<<"PASS Forge physical receipts cases=256 HOST_ONLY\n";
}
