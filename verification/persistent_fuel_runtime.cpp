#include "runtime/CooperationBudget.hpp"
#include "runtime/actor_frames.hpp"
#include <array>
#include <cstdint>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <thread>
using oresforge::runtime::CooperationBudget;
using oresforge::runtime::ActorFrameStack;
static void check(bool ok) { if (!ok) throw std::runtime_error("fuel refinement mismatch"); }
template<class E, class F> static void rejects(F&& f) {
  bool caught=false; try { f(); } catch(const E&) { caught=true; } check(caught);
}
enum class Status { Normal, Poll, Full, Exhausted, Invalid };
struct Oracle {
  std::uint64_t initial, consumed=0, work=0, backedges=0;
  Status step(std::uint64_t weight, bool admit, bool edge) {
    if(weight<1 || weight>128) return Status::Invalid;
    if(weight>initial-consumed) return Status::Exhausted;
    if(admit && work+weight>512) return Status::Full;
    auto before=consumed/128;
    consumed+=weight; work+=weight;
    if(edge) ++backedges;
    return consumed/128!=before?Status::Poll:Status::Normal;
  }
  void reset(){work=backedges=0;}
};
static Status actual(CooperationBudget& b,std::uint64_t w,bool admit,bool edge) {
  try {
    if(admit) {
      auto result=b.admit_operation(w);
      if(result==CooperationBudget::Admission::DispatchFull)return Status::Full;
      return result==CooperationBudget::Admission::Poll?Status::Poll:Status::Normal;
    }
    return (edge?b.charge_backedge(w):b.charge_operation(w))?Status::Poll:Status::Normal;
  }catch(const std::invalid_argument&){return Status::Invalid;}
   catch(const std::runtime_error&){return Status::Exhausted;}
}
int main(){
  static_assert(CooperationBudget::kMaxFuel==100000000);
  static_assert(CooperationBudget::kMaxBlockWeight==128);
  static_assert(CooperationBudget::kDispatchWorkLimit==512);
  static_assert(CooperationBudget::kPollInterval==128);
  std::uint64_t cases=0,full=0,exhausted=0,invalid=0,polls=0;
  constexpr std::array<std::uint64_t,12> weights{0,1,2,63,64,127,128,129,255,512,100000000,UINT64_MAX};
  constexpr std::array<std::uint64_t,15> limits{1,2,63,127,128,129,255,256,511,512,513,1023,1024,1025,100000000};
  for(auto limit:limits)for(unsigned pattern=0;pattern<128;++pattern){
    CooperationBudget b(limit);Oracle o{limit};
    std::uint64_t seed=pattern+1;
    for(unsigned i=0;i<1024;++i){
      seed=seed*6364136223846793005ULL+1442695040888963407ULL;
      if(i%((pattern%31)+1)==0){b.begin_dispatch();o.reset();}
      auto w=weights[static_cast<std::size_t>((seed>>32)%weights.size())];
      bool admit=(seed&1)!=0,edge=!admit&&(seed&2)!=0;
      auto expected=o.step(w,admit,edge), observed=actual(b,w,admit,edge);
      check(expected==observed);
      check(b.remaining_fuel()==o.initial-o.consumed);
      check(b.backedges_this_dispatch()==o.backedges);
      ++cases;full+=observed==Status::Full;exhausted+=observed==Status::Exhausted;
      invalid+=observed==Status::Invalid;polls+=observed==Status::Poll;
    }
  }
  check(cases==1966080 && full && exhausted && invalid && polls);
  // Exact 512 ceiling, both precedence branches, soft-charge distinction.
  CooperationBudget b(1025);
  for(int i=0;i<4;++i)check(b.admit_operation(128)==CooperationBudget::Admission::Poll);
  check(b.admit_operation(1)==CooperationBudget::Admission::DispatchFull);
  check(b.remaining_fuel()==513);
  check(b.charge_operation(128)); // trusted observational path is deliberately soft
  check(b.admit_operation(1)==CooperationBudget::Admission::DispatchFull);
  b.begin_dispatch();check(b.remaining_fuel()==385);
  for(int i=0;i<3;++i)check(b.admit_operation(128)==CooperationBudget::Admission::Poll);
  check(b.admit_operation(1)==CooperationBudget::Admission::Continue);
  rejects<std::runtime_error>([&]{(void)b.admit_operation(1);});
  check(b.remaining_fuel()==0);
  // Exercise the actual actor-owned budget across real carrier migration.
  std::uint64_t migrated=0, denied=0;
  for(std::uint64_t fuel=1;fuel<=32;++fuel){
    ActorFrameStack actor(1,1,2,16,fuel), sibling(1,1,2,16,64);
    ActorFrameStack::Token stale;
    for(std::uint64_t n=0;n<fuel;++n){
      std::exception_ptr error;
      std::thread carrier([&]{try{
        ActorFrameStack::Turn turn(actor), peer(sibling);
        auto t=actor.current_turn(), p=sibling.current_turn();
        check(actor.remaining_fuel(t)==fuel-n);
        check(sibling.remaining_fuel(p)==64);
        rejects<std::logic_error>([&]{actor.admit_bounded_callback(p);});
        rejects<std::logic_error>([&]{actor.admit_bounded_callback(stale);});
        bool foreign_denied=false;
        std::thread intruder([&]{try{actor.admit_bounded_callback(t);}catch(const std::logic_error&){foreign_denied=true;}});
        intruder.join();check(foreign_denied);
        check(actor.remaining_fuel(t)==fuel-n && !actor.poisoned());
        actor.admit_bounded_callback(t);
        check(actor.remaining_fuel(t)==fuel-n-1);
        stale=t;
      }catch(...){error=std::current_exception();}});
      carrier.join();if(error)std::rethrow_exception(error);
      ++migrated;
    }
    {
      ActorFrameStack::Turn turn(actor);
      auto t=actor.current_turn();check(actor.remaining_fuel(t)==0);
      (void)actor.push(t,4);
      rejects<std::runtime_error>([&]{actor.admit_bounded_callback(t);});
      check(actor.poisoned());
      rejects<std::logic_error>([&]{(void)actor.remaining_fuel(t);});
    }
    rejects<std::logic_error>([&]{ActorFrameStack::Turn turn(actor);});
    {ActorFrameStack::Turn turn(sibling);auto p=sibling.current_turn();check(sibling.remaining_fuel(p)==64);}
    ++denied;
  }
  {
    ActorFrameStack actor(1,1,2,16,513);
    ActorFrameStack::Turn turn(actor);auto t=actor.current_turn();
    for(int i=0;i<512;++i)actor.admit_bounded_callback(t);
    check(actor.remaining_fuel(t)==1);
    rejects<std::runtime_error>([&]{actor.admit_bounded_callback(t);});
    check(actor.poisoned());
  }
  check(migrated==528 && denied==32);
  std::cout<<"PERSISTENT_FUEL_RUNTIME_PASS cases="<<cases<<" full="<<full<<" exhausted="<<exhausted<<" invalid="<<invalid<<" polls="<<polls<<" carrier_turns="<<migrated<<" poisoned="<<denied+1<<"\n";
}
