#include "runtime/durable_wake_bridge_v1.hpp"
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <thread>
using namespace oresforge::runtime::durable;
static unsigned checks=0;
static void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);++checks;}
int main(){
  using B=DurableWakeBridgeV1<2>;using S=B::Status;
  B b,other;
  require(b.offer("t","a","s")==S::Accepted,"offer");
  require(b.offer("t","a","s")==S::Coalesced,"queued coalesce");
  require(b.offer("u","a","s")==S::Accepted,"tenant distinct");
  require(b.offer("t","b","s")==S::Full,"capacity");
  auto a=b.take();require(a.ticket&&a.ticket->key.identity().tenant=="t","FIFO");
  require(other.finish(*a.ticket,false)==S::Stale,"foreign bridge");
  require(b.offer("t","a","s")==S::Coalesced,"in-flight coalesce");
  require(b.finish(*a.ticket,false)==S::Accepted,"dirty requeue");
  require(b.finish(*a.ticket,false)==S::Stale,"duplicate finish");
  auto u=b.take();require(u.ticket&&u.ticket->key.identity().tenant=="u","FIFO after requeue");
  require(b.finish(*u.ticket,false)==S::Accepted,"finish");
  auto again=b.take();require(again.ticket&&again.ticket->serial!=a.ticket->serial,"fresh serial");
  require(b.finish(*a.ticket,false)==S::Stale,"old ticket");
  require(b.finish(*again.ticket,true)==S::Accepted,"retry");
  auto retry=b.take();require(retry.ticket&&retry.ticket->key==again.ticket->key,"retry retains key");
  require(b.finish(*retry.ticket,false)==S::Accepted&&b.take().status==S::Empty,"drain");
  require(b.offer("","a","s")==S::Invalid&&b.offer("t","a",std::string(129,'x'))==S::Invalid,"invalid key");
  require(b.offer("t","a",std::string(128,'x'))==S::Accepted,"max key");
  auto max=b.take();require(max.ticket&&max.ticket->key.identity().slot.size()==128,"exact key roundtrip");
  require(b.finish(*max.ticket,false)==S::Accepted,"finish max");
  DurableWakeBridgeV1<1,1> tiny;
  require(tiny.offer("t","a","s")==decltype(tiny)::Status::Accepted,"tiny offer");
  auto last=tiny.take();require(last.ticket&&tiny.finish(*last.ticket,false)==decltype(tiny)::Status::Accepted,"last ticket");
  require(tiny.offer("t","a","s")==decltype(tiny)::Status::Exhausted,"no wrap");
  using Limited=DurableWakeBridgeV1<2,2>;using L=Limited::Status;
  Limited limited;
  require(limited.offer("t","a","s")==L::Accepted,"reserve first");
  require(limited.offer("t","b","s")==L::Accepted,"reserve second");
  require(limited.offer("t","a","s")==L::Coalesced,"reserved queued hint coalesces");
  auto first=limited.take();
  require(first.ticket&&limited.offer("t","a","s")==L::Exhausted,"cannot accept dirty without serial");
  require(limited.finish(*first.ticket,true)==L::Exhausted,"retry exhaustion explicit");
  auto second=limited.take();
  require(second.ticket&&second.ticket->serial==2,"reserved second issued");
  require(limited.finish(*second.ticket,false)==L::Accepted&&limited.take().status==L::Empty,"no stranded queue");
  Limited dirty;
  require(dirty.offer("t","a","s")==L::Accepted,"dirty initial");
  auto df=dirty.take();
  require(df.ticket&&dirty.offer("t","a","s")==L::Coalesced,"reserve dirty retry");
  require(dirty.offer("t","a","s")==L::Coalesced&&dirty.offer("t","b","s")==L::Exhausted,"dirty reservation unique");
  require(dirty.finish(*df.ticket,false)==L::Accepted,"dirty requeue");
  auto dr=dirty.take();
  require(dr.ticket&&dr.ticket->serial==2&&dirty.finish(*dr.ticket,false)==L::Accepted,"dirty reservation issued");
  // Actual SQLite discovery on a worker, independent scheduler-side consumer.
  char name[]="/tmp/forge-wake-XXXXXX";const char* dir=mkdtemp(name);
  if(!dir)throw std::runtime_error("mkdtemp");
  try{
    const std::string path=std::string(dir)+"/wake.sqlite";
    SqliteCommandInbox store(path);
    for(int i=0;i<8;++i){Identity id{"t","a"+std::to_string(i),"main"};store.grant_epoch(id.tenant,id.actor,1);
      for(int j=0;j<3;++j)require(store.schedule_timer(id,1,"timer"+std::to_string(j),0,{})==SqliteCommandInbox::TimerStatus::Scheduled,"timer fixture");}
    DurableWakeScanV1<2> scanner;using P=decltype(scanner)::Progress;
    std::atomic<bool> done=false,failed=false;std::atomic<unsigned> full=0;
    std::thread worker([&]{try{
      // Fill deterministically before releasing the consumer.
      auto p=scanner.step(store,b,0,24);if(p!=P::Backpressure)throw std::runtime_error("expected pressure");
      ++full;
      do{if(failed.load())break;p=scanner.step(store,b,0,24);if(p==P::Backpressure){++full;std::this_thread::yield();}
        else if(p==P::Exhausted)throw std::runtime_error("exhausted");
      }while(p!=P::Sweep);
    }catch(...){failed=true;}done=true;});
    std::array<bool,8> seen{};unsigned distinct=0;
    while(!done.load()&&!full.load())std::this_thread::yield();
    for(;;){const bool finished=done.load();auto t=b.take();
      if(t.status==S::Busy){std::this_thread::yield();continue;}
      if(t.status==S::Empty){if(finished)break;std::this_thread::yield();continue;}
      if(!t.ticket){failed=true;break;}
      const auto& key=t.ticket->key;
      const auto i=static_cast<unsigned>(key.actor[1]-'0');
      if(i>=seen.size()||key.tenant[0]!='t'){failed=true;break;}
      if(!seen[i]){seen[i]=true;++distinct;}
      S status;do{status=b.finish(*t.ticket,false);if(status==S::Busy)std::this_thread::yield();}while(status==S::Busy);
      if(status!=S::Accepted){failed=true;break;}
    }
    worker.join();
    require(!failed&&distinct==8&&full>0,"worker preserves rejected cursor under pressure");
    // Storage pump is separate from scheduler hint dispatch; no guest executes.
    for(int i=0;i<8;++i){Identity id{"t","a"+std::to_string(i),"main"};
      require(store.pump_due_timers(id,1,0).newly_queued==3,"pump actual storage");}
    std::filesystem::remove_all(dir);
  }catch(...){std::filesystem::remove_all(dir);throw;}
  std::cout<<"FORGE_WAKE_BRIDGE_HOST_PASS|checks="<<checks<<"|guest_atto=0\n";
}
