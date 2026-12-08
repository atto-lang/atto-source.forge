// Complete SQLite provider and bounded wake bridge; no compiled guest.
#include "runtime/durable_wake_bridge_v1.hpp"
#include <cstdlib>
#include <filesystem>
#include <future>
#include <iostream>
#include <set>
using namespace oresforge::runtime::durable;
using B=DurableWakeBridgeV1<2>;using S=B::Status;using T=SqliteCommandInbox::TimerStatus;
static unsigned checks=0;
static void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);++checks;}
template<class F>static bool rejects(F f){try{f();return false;}catch(const std::exception&){return true;}}
int main(){
  char name[]="/tmp/forge-timer-wake-integration-XXXXXX";const char* dir=mkdtemp(name);
  if(!dir)throw std::runtime_error("mkdtemp");
  const std::string path=std::string(dir)+"/provider.sqlite";
  try{
    {
      SqliteCommandInbox store(path),worker(path);
      for(unsigned i=0;i<8;++i){Identity id{"t","a"+std::to_string(i),"s"};store.grant_epoch(id.tenant,id.actor,1);store.begin_activation(id,1,0);
        for(unsigned j=0;j<18;++j)require(store.schedule_timer(id,1,"timer"+std::to_string(j),j,{7},1)==T::Scheduled,"schedule fixture");
        require(store.enqueue_timer(id,1,"timer17",16,1)==T::NotDue,"early enqueue denied");
      }
      B bridge;DurableWakeScanV1<2> scanner;using P=decltype(scanner)::Progress;
      std::set<std::string> visited;unsigned pressure=0;
      // Deliberately interleave scanning and pumping with only two resident hints.
      for(unsigned step=0;step<1024;++step){
        const auto p=scanner.step(store,bridge,18,144);
        require(p!=P::Exhausted,"scanner serial budget");if(p==P::Backpressure)++pressure;
        for(;;){auto w=bridge.take();if(w.status==S::Empty)break;
          require(w.status==S::Accepted&&w.ticket.has_value(),"take hint");
          const auto id=w.ticket->key.identity();
          const auto batch=worker.pump_due_timers(id,1,18,1);
          require(batch.queued.size()==16&&batch.next_due==16,"bounded pump preserves pending tail");
          for(unsigned j=0;j<16;++j)require(batch.queued[j].due==j,"ordered queue");
          visited.insert(id.actor);
          require(bridge.finish(*w.ticket,false)==S::Accepted,"finish hint");
          require(bridge.finish(*w.ticket,false)==S::Stale,"duplicate completion rejected");
        }
        if(p==P::Sweep)break;
        if(step==1023)throw std::runtime_error("scanner failed to complete");
      }
      require(visited.size()==8&&pressure>0,"all identities discovered under pressure");
      for(unsigned i=0;i<8;++i){const Identity id{"t","a"+std::to_string(i),"s"};
        auto r=store.consume_timer(id,1,"timer0",0,{{1,{9}}},{3},1,{{"sink",{5}}});
        require(!r.duplicate&&r.last_version==1,"timer commits once");
        require(store.pending_outbox(id,1,1,16).size()==1,"one effect");
        auto retry=worker.consume_timer(id,1,"timer0",0,{{1,{8}}},{4},1,{{"sink",{6}}});
        require(retry.duplicate&&retry.reply==std::vector<std::uint8_t>{3},"original receipt");
        require(worker.pending_outbox(id,1,1,16).size()==1,"retry does not append effect");
        auto refill=worker.pump_due_timers(id,1,18,1);
        require(refill.newly_queued==1&&refill.queued.size()==16&&refill.next_due==17,"refill");
        store.retire_activation(id,1,1);store.begin_activation(id,1,1);
        require(rejects([&]{worker.pump_due_timers(id,1,18,1);}),"stale pump rejected");
        require(worker.pump_due_timers(id,1,0,2).queued.size()==16,"queued work survives clock regression");
      }
    }
    {
      SqliteCommandInbox store(path);
      for(unsigned i=0;i<8;++i){const Identity id{"t","a"+std::to_string(i),"s"};
        const auto r=store.resolve_timer_receipt(id,1,"timer0",2);
        require(r&&r->last_version==1&&r->reply==std::vector<std::uint8_t>{3},"reopen timer receipt");
        require(store.pending_outbox(id,1,2,16).size()==1,"reopen effect");
        require(store.list_timers(id,1,2).size()==18,"retained inventory");
      }
    }
  }catch(...){std::filesystem::remove_all(dir);throw;}
  std::filesystem::remove_all(dir);
  std::cout<<"FORGE_TIMER_WAKE_INTEGRATION_HOST_PASS|checks="<<checks<<"|guest_atto=0\n";
}
