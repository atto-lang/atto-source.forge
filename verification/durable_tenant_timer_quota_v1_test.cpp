// Prepopulate schema-valid scheduled timers, then exercise actual provider admission.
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
struct Raw{
  sqlite3* db=nullptr;
  explicit Raw(const std::string& path){if(sqlite3_open(path.c_str(),&db)!=SQLITE_OK){if(db)sqlite3_close(db);throw std::runtime_error("open");}}
  ~Raw(){sqlite3_close(db);}
  Raw(const Raw&)=delete;
  void sql(const char* q){if(sqlite3_exec(db,q,nullptr,nullptr,nullptr)!=SQLITE_OK)throw std::runtime_error(sqlite3_errmsg(db));}
  int count(const char* q){sqlite3_stmt* p=nullptr;if(sqlite3_prepare_v2(db,q,-1,&p,nullptr)!=SQLITE_OK)throw std::runtime_error("prepare");const auto rc=sqlite3_step(p);const auto n=rc==SQLITE_ROW?sqlite3_column_int(p,0):-1;sqlite3_finalize(p);return n;}
};
int main(){
  char name[]="/tmp/forge-tenant-quota-XXXXXX";const char* dir=mkdtemp(name);if(!dir)throw std::runtime_error("mkdtemp");
  const std::string path=std::string(dir)+"/provider.sqlite";
  const Identity left{"t","left","s"},right{"t","right","s"},other{"u","left","s"};
  try{
    {SqliteCommandInbox s(path);for(const auto& id:{left,right,other}){s.grant_epoch(id.tenant,id.actor,1);s.begin_activation(id,1,0);}}
    // Existing timers represent 64 actors across four slots, below every
    // individual actor/slot limit. SQL setup avoids quadratic admission cost.
    {Raw r(path);r.sql("BEGIN IMMEDIATE; WITH RECURSIVE n(i) AS (VALUES(0) UNION ALL SELECT i+1 FROM n WHERE i<63) INSERT INTO durable_fences SELECT 't','seed'||i,1 FROM n; WITH RECURSIVE n(i) AS (VALUES(0) UNION ALL SELECT i+1 FROM n WHERE i<65531) INSERT INTO durable_timers_v1(tenant,actor,slot,timer,due,payload,phase) SELECT 't','seed'||(i/1024),'s'||((i/256)%4),'timer'||(i%256),100,X'',0 FROM n; COMMIT");
      require(r.count("SELECT count(*) FROM durable_timers_v1 WHERE tenant='t'")==65532,"seeded tenant boundary");
      require(r.count("SELECT count(DISTINCT actor) FROM durable_timers_v1 WHERE tenant='t'")==64,"64 seed actors");
      require(r.count("SELECT max(n) FROM (SELECT count(*) AS n FROM durable_timers_v1 GROUP BY tenant,actor)")==1024,"actor cap respected");}
    {
      SqliteCommandInbox s(path),t(path);std::barrier start(2);
      auto compete=[&](SqliteCommandInbox& db,const Identity& id){start.arrive_and_wait();unsigned admitted=0;for(unsigned i=0;i<4;++i){const auto status=db.schedule_timer(id,1,"new"+std::to_string(i),100,{},1);if(status==S::Scheduled)++admitted;else if(status!=S::Full)throw std::runtime_error("unexpected status");}return admitted;};
      auto a=std::async(std::launch::async,[&]{return compete(s,left);});auto b=std::async(std::launch::async,[&]{return compete(t,right);});
      require(a.get()+b.get()==4,"tenant race admits exactly remaining capacity");
      require(s.list_timers(left,1,1).size()+s.list_timers(right,1,1).size()==4,"actual admitted rows");
      require(s.schedule_timer(left,1,"overflow",100,{},1)==S::Full,"tenant cap despite actor headroom");
      require(s.schedule_timer(other,1,"foreign",100,{},1)==S::Scheduled,"tenant isolation");
      auto timers=s.list_timers(left,1,1);Identity owner=left;if(timers.empty()){owner=right;timers=s.list_timers(right,1,1);}
      require(!timers.empty(),"admitted timer");const auto id=timers.front().id;
      require(s.cancel_timer(owner,1,id,1)==S::Cancelled,"cancel at cap");
      require(s.schedule_timer(owner,1,id,100,{},1)==S::Cancelled,"retained duplicate at cap");
      require(s.schedule_timer(owner,1,"extra",100,{},1)==S::Full,"cancel cannot free replay record");
    }
    {SqliteCommandInbox s(path);require(s.schedule_timer(right,1,"reopen",100,{},1)==S::Full,"reopen tenant cap");require(s.list_timers(other,1,1).size()==1,"foreign row retained");}
    {Raw r(path);require(r.count("SELECT count(*) FROM durable_timers_v1 WHERE tenant='t'")==65536,"tenant inventory exact");require(r.count("SELECT count(*) FROM durable_timers_v1 WHERE tenant='u'")==1,"foreign inventory exact");}
  }catch(...){std::filesystem::remove_all(dir);throw;}
  std::filesystem::remove_all(dir);std::cout<<"FORGE_TENANT_TIMER_QUOTA_HOST_PASS|checks="<<checks<<"|seeded=65532|guest_atto=0\n";
}
