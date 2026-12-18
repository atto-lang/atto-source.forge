// Host provider: migration from a reservation-free schema, concurrent admission and rollback.
#include "runtime/durable_command_inbox_v1.hpp"
#include <barrier>
#include <cstdlib>
#include <filesystem>
#include <future>
#include <iostream>
using namespace oresforge::runtime::durable;
using S=SqliteCommandInbox::TimerStatus;
static unsigned checks=0;
static void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);++checks;}
template<class F>static bool rejects(F f){try{f();return false;}catch(const std::exception&){return true;}}
struct Raw{
  sqlite3* db=nullptr;
  explicit Raw(const std::string& path){if(sqlite3_open(path.c_str(),&db)!=SQLITE_OK){if(db)sqlite3_close(db);throw std::runtime_error("open");}}
  ~Raw(){sqlite3_close(db);}
  Raw(const Raw&)=delete;
  void sql(const char* q){if(sqlite3_exec(db,q,nullptr,nullptr,nullptr)!=SQLITE_OK)throw std::runtime_error(sqlite3_errmsg(db));}
  int count(const char* q){sqlite3_stmt* st=nullptr;if(sqlite3_prepare_v2(db,q,-1,&st,nullptr)!=SQLITE_OK)throw std::runtime_error("prepare");const auto rc=sqlite3_step(st);const int n=rc==SQLITE_ROW?sqlite3_column_int(st,0):-1;sqlite3_finalize(st);return n;}
};
int main(){
  char name[]="/tmp/forge-reservation-migration-XXXXXX";const char* dir=mkdtemp(name);if(!dir)throw std::runtime_error("mkdtemp");const std::string path=std::string(dir)+"/provider.sqlite";
  const Identity legacy{"t","legacy","s"},left{"t","a","left"},right{"t","a","right"};
  const std::vector<Event> events{{1,{7}}};
  try{
    {SqliteCommandInbox s(path);for(const auto& id:{legacy,left}){s.grant_epoch(id.tenant,id.actor,1);s.begin_activation(id,1,0);}
      require(s.schedule_timer(legacy,1,"old",0,{},1)==S::Scheduled,"legacy schedule");
      require(s.enqueue_timer(legacy,1,"old",0,1)==S::Queued,"legacy queued");
      require(s.schedule_timer(legacy,1,"cancelled",0,{},1)==S::Scheduled,"legacy cancel fixture");
      require(s.cancel_timer(legacy,1,"cancelled",1)==S::Cancelled,"legacy cancelled");}
    // Reproduce the pre-feature schema; all legacy rows have zero reservation.
    {Raw r(path);r.sql("DROP TABLE durable_timer_receipt_reservations_v1; BEGIN IMMEDIATE; WITH RECURSIVE n(i) AS (VALUES(0) UNION ALL SELECT i+1 FROM n WHERE i<1021) INSERT INTO durable_timers_v1(tenant,actor,slot,timer,due,payload,phase) SELECT 't','a','s'||(i/256),'timer'||(i%256),0,zeroblob(65536),0 FROM n; COMMIT");}
    {SqliteCommandInbox s(path);require(s.schedule_timer(legacy,1,"old",0,{},1)==S::Queued,"legacy retry after migration");require(s.consume_timer(legacy,1,"old",0,events,{9},1).last_version==1,"legacy consumption after migration");require(s.schedule_timer(legacy,1,"cancelled",0,{},1)==S::Cancelled,"legacy cancellation retained");}
    {Raw r(path);require(r.count("SELECT count(*) FROM durable_timer_receipt_reservations_v1")==0,"migration does not assign reservations to legacy rows");r.sql("CREATE TRIGGER injected_reservation BEFORE INSERT ON durable_timer_receipt_reservations_v1 BEGIN SELECT RAISE(ABORT,'injected'); END");}
    {SqliteCommandInbox s(path);require(rejects([&]{s.schedule_timer(left,1,"fault",0,{},1,131072);}),"reservation insert fault");require(s.list_timers(left,1,1).empty(),"timer insert rolled back with reservation");}
    {Raw r(path);r.sql("DROP TRIGGER injected_reservation");require(r.count("SELECT count(*) FROM durable_timer_receipt_reservations_v1")==0,"no orphan on insert rollback");}
    Identity winner=left,loser=right;
    {SqliteCommandInbox s(path),t(path);std::barrier start(2);auto race=[&](SqliteCommandInbox& db,const Identity& id){start.arrive_and_wait();return db.schedule_timer(id,1,"race",0,{},1,131072);};auto a=std::async(std::launch::async,[&]{return race(s,left);});auto b=std::async(std::launch::async,[&]{return race(t,right);});const auto x=a.get(),y=b.get();require((x==S::Scheduled&&y==S::Full)||(y==S::Scheduled&&x==S::Full),"one reservation admitted");if(y==S::Scheduled){winner=right;loser=left;}require(s.list_timers(loser,1,1).empty(),"losing timer absent");require(s.enqueue_timer(winner,1,"race",0,1)==S::Queued,"winner queued");}
    {Raw r(path);require(r.count("SELECT count(*) FROM durable_timer_receipt_reservations_v1")==1,"one persistent reservation");r.sql("CREATE TRIGGER injected_consume BEFORE UPDATE OF phase ON durable_timers_v1 WHEN NEW.phase=2 BEGIN SELECT RAISE(ABORT,'injected'); END");}
    {SqliteCommandInbox s(path);require(rejects([&]{s.consume_timer(winner,1,"race",0,events,{},1);}),"consume fault");require(s.load_recovery_bundle(winner,1,1,"line").head==0,"head rollback");require(!s.resolve_timer_receipt(winner,1,"race",1),"receipt absent on rollback");require(s.schedule_timer(winner,1,"race",0,{},1,131072)==S::Queued,"reservation retained after rollback");}
    {Raw r(path);r.sql("DROP TRIGGER injected_consume");}
    {SqliteCommandInbox s(path);require(s.consume_timer(winner,1,"race",0,events,{},1).last_version==1,"retry consumes");require(s.schedule_timer(loser,1,"race",0,{},1,131059)==S::Scheduled,"unused reservation released");require(s.resolve_timer_receipt(legacy,1,"old",1)->reply==std::vector<std::uint8_t>{9},"legacy receipt remains");s.retire_activation(winner,1,1);s.begin_activation(winner,1,1);require(rejects([&]{s.schedule_timer(winner,1,"race",0,{},1,131072);}),"retired generation rejected");require(s.schedule_timer(winner,1,"race",0,{},2,131072)==S::Consumed,"replacement retains reservation identity");}
  }catch(...){std::filesystem::remove_all(dir);throw;}
  std::filesystem::remove_all(dir);std::cout<<"FORGE_TIMER_RESERVATION_MIGRATION_HOST_PASS|checks="<<checks<<"|guest_atto=0\n";
}
