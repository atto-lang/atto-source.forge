// Candidate: explicit opt-in receipt reservation; legacy timers unchanged.
#include "runtime/durable_command_inbox_v1.hpp"
#include <cstdlib>
#include <filesystem>
#include <iostream>
using namespace oresforge::runtime::durable;
using S=SqliteCommandInbox::TimerStatus;
static unsigned checks=0;
static void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);++checks;}
template<class F> static bool error(F f,const char* reason){try{f();return false;}catch(const std::exception& e){return std::string(e.what())==reason;}}
static void raw(const std::string& path,const char* sql){sqlite3* p=nullptr;if(sqlite3_open(path.c_str(),&p)!=SQLITE_OK){if(p)sqlite3_close(p);throw std::runtime_error("open");}const auto rc=sqlite3_exec(p,sql,nullptr,nullptr,nullptr);sqlite3_close(p);if(rc!=SQLITE_OK)throw std::runtime_error("seed");}
int main(){
  char name[]="/tmp/forge-timer-reserve-XXXXXX";const char* dir=mkdtemp(name);if(!dir)throw std::runtime_error("mkdtemp");
  const std::string path=std::string(dir)+"/provider.sqlite";
  const Identity id{"t","a","s3"},old{"t","a","s0"},b{"t","b","s3"},bo{"t","b","s0"};
  const std::vector<Event> small{{1,{7}}}; // 13-byte encoded batch
  try{
    {SqliteCommandInbox s(path);for(const auto& x:{id,b}){s.grant_epoch(x.tenant,x.actor,1);s.begin_activation(x,1,0);}}
    raw(path,"BEGIN IMMEDIATE; WITH RECURSIVE n(i) AS (VALUES(0) UNION ALL SELECT i+1 FROM n WHERE i<1022) INSERT INTO durable_timers_v1(tenant,actor,slot,timer,due,payload,phase) SELECT 't','a','s'||(i/256),'timer'||(i%256),0,zeroblob(65536),0 FROM n; INSERT INTO durable_timers_v1(tenant,actor,slot,timer,due,payload,phase) SELECT tenant,'b',slot,timer,due,payload,phase FROM durable_timers_v1 WHERE actor='a'; COMMIT");
    {
      SqliteCommandInbox s(path);const std::vector<std::uint8_t> payload(65523,1),too_large(65524,1);
      require(s.schedule_timer(id,1,"too-large",0,too_large,1,13)==S::Full,"reservation counted at admission");
      require(s.schedule_timer(id,1,"reserved",0,payload,1,13)==S::Scheduled,"exact capacity");
      require(s.schedule_timer(id,1,"reserved",0,payload,1,13)==S::Scheduled,"identical retry");
      require(error([&]{s.schedule_timer(id,1,"reserved",0,payload,1,14);},"TIMER_ID_CONFLICT"),"reservation immutable");
      require(error([&]{s.schedule_timer(id,1,"reserved",0,payload,1);},"TIMER_ID_CONFLICT"),"legacy retry cannot change reservation");
      require(s.enqueue_timer(old,1,"timer0",0,1)==S::Queued,"legacy queued");
      require(error([&]{s.consume_timer(old,1,"timer0",0,small,{},1);},"ACTOR_RETAINED_BYTES_FULL"),"legacy starvation reproduced");
      require(s.load_recovery_bundle(old,1,1,"line").head==0,"failed legacy turn rollback");
      require(s.enqueue_timer(id,1,"reserved",0,1)==S::Queued,"reserved queued");
      require(error([&]{s.consume_timer(id,1,"reserved",0,small,{1},1);},"TIMER_RECEIPT_RESERVATION_EXCEEDED"),"oversized receipt rejected");
      require(s.load_recovery_bundle(id,1,1,"line").head==0,"oversize rollback");
      require(s.consume_timer(id,1,"reserved",0,small,{},1).last_version==1,"reserved receipt commits at full timer budget");
      require(s.consume_timer(id,1,"reserved",0,small,{1},1).duplicate,"duplicate ignores changed proposed receipt");
      require(s.schedule_timer(b,1,"cancel",0,{},1,65536)==S::Scheduled,"reserve remaining capacity");
      require(s.enqueue_timer(bo,1,"timer0",0,1)==S::Queued,"other legacy queued");
      require(error([&]{s.consume_timer(bo,1,"timer0",0,small,{},1);},"ACTOR_RETAINED_BYTES_FULL"),"reservation holds capacity");
      require(s.cancel_timer(b,1,"cancel",1)==S::Cancelled,"cancel releases reserved charge");
      require(s.consume_timer(bo,1,"timer0",0,small,{},1).last_version==1,"released capacity usable");
      require(s.schedule_timer(b,1,"cancel",0,{},1,65536)==S::Cancelled,"cancel retry retains immutable reservation identity");
    }
    {SqliteCommandInbox s(path);require(s.resolve_timer_receipt(id,1,"reserved",1)->last_version==1,"receipt survives reopen");require(s.schedule_timer(id,1,"reserved",0,std::vector<std::uint8_t>(65523,1),1,13)==S::Consumed,"reservation identity survives reopen");}
  }catch(...){std::filesystem::remove_all(dir);throw;}
  std::filesystem::remove_all(dir);std::cout<<"FORGE_TIMER_RECEIPT_RESERVATION_CANDIDATE_PASS|checks="<<checks<<"|guest_atto=0\n";
}
