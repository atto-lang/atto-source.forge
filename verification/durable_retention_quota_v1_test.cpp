// Exact quota helper test with minimal indexed fixture tables; not full provider.
#include "runtime/durable_retention_quota_v1.hpp"
#include <cstdlib>
#include <filesystem>
#include <future>
#include <iostream>
using namespace oresforge::runtime::durable;
static unsigned checks=0;
static void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);++checks;}
struct Db {
  sqlite3* db=nullptr;
  explicit Db(const std::string& path){
    if(sqlite3_open(path.c_str(),&db)!=SQLITE_OK){if(db)sqlite3_close(db);throw std::runtime_error("open");}
    sqlite3_busy_timeout(db,10000);
  }
  ~Db(){sqlite3_close(db);}
  Db(const Db&)=delete;
  void sql(const std::string& query){if(sqlite3_exec(db,query.c_str(),nullptr,nullptr,nullptr)!=SQLITE_OK)throw std::runtime_error(sqlite3_errmsg(db));}
};
template<class F>static bool fails(F f,const char* expected){try{f();return false;}catch(const std::exception& e){return std::string(e.what())==expected;}}
int main(){
  char name[]="/tmp/forge-retention-XXXXXX";const char* dir=mkdtemp(name);
  if(!dir)throw std::runtime_error("mkdtemp");
  const std::string path=std::string(dir)+"/quota.sqlite";
  try{
    Db s(path);s.sql("PRAGMA journal_mode=WAL");s.sql("PRAGMA synchronous=FULL");
    const RetainedKindV1 kinds[]={RetainedKindV1::Command,RetainedKindV1::Event,RetainedKindV1::Timer,RetainedKindV1::Outbox};
    const std::string actor="a";
    for(auto kind:kinds){
      const std::string table=retained_table_v1(kind);const auto limit=retained_limit_v1(kind);
      s.sql("CREATE TABLE "+table+"(tenant TEXT,actor TEXT,slot TEXT,k INTEGER,PRIMARY KEY(tenant,actor,slot,k)) STRICT");
      require(fails([&]{require_retained_quota_v1(s.db,kind,"t",actor,1);},"RETAINED_QUOTA_REQUIRES_WRITE_TRANSACTION"),"reject autocommit");
      s.sql("BEGIN");
      require(fails([&]{require_retained_quota_v1(s.db,kind,"t",actor,1);},"RETAINED_QUOTA_REQUIRES_WRITE_TRANSACTION"),"reject deferred transaction");s.sql("ROLLBACK");
      s.sql("BEGIN IMMEDIATE");
      s.sql("WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<"+std::to_string(limit.actor-1)+") INSERT INTO "+table+" SELECT 't','a','s'||(i%8),i FROM n");
      require_retained_quota_v1(s.db,kind,"t",actor,1);++checks;
      require(fails([&]{require_retained_quota_v1(s.db,kind,"t",actor,2);},"ACTOR_RETAINED_QUOTA_FULL"),"actor across slots");
      require_retained_quota_v1(s.db,kind,"t","b",2);++checks;
      require(!retained_scope_fits_v1(s.db,kind,"t",&actor,0,1),"zero cap");
      require(!retained_scope_fits_v1(s.db,kind,"t",&actor,262145,1),"unsupported cap");
      s.sql("COMMIT");
      s.sql("BEGIN IMMEDIATE");
      s.sql("WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<"+std::to_string(limit.tenant-limit.actor)+") INSERT INTO "+table+" SELECT 't','b'||(i%1024),'s',i FROM n");
      require_retained_quota_v1(s.db,kind,"t","fresh",1);++checks;
      require(fails([&]{require_retained_quota_v1(s.db,kind,"t","fresh",2);},"TENANT_RETAINED_QUOTA_FULL"),"tenant across actors");
      require_retained_quota_v1(s.db,kind,"other",actor,2);++checks;
      s.sql("ROLLBACK");
      s.sql("BEGIN IMMEDIATE");
      require_retained_quota_v1(s.db,kind,"t","fresh",2);++checks;
      s.sql("COMMIT");
    }
    // One actor allowance left. BEGIN IMMEDIATE serializes the actual insert.
    auto insert=[&](int i){Db d(path);d.sql("BEGIN IMMEDIATE");
      try{require_retained_quota_v1(d.db,RetainedKindV1::Timer,"t",actor,1);}
      catch(const std::runtime_error& e){d.sql("ROLLBACK");if(std::string(e.what())!="ACTOR_RETAINED_QUOTA_FULL")throw;return 0;}
      d.sql("INSERT INTO durable_timers_v1 VALUES('t','a','new',"+std::to_string(i)+")");d.sql("COMMIT");return 1;};
    auto a=std::async(std::launch::async,[&]{return insert(1);});
    auto b=std::async(std::launch::async,[&]{return insert(2);});
    require(a.get()+b.get()==1,"one remaining allowance spent once");
    Db reopened(path);reopened.sql("BEGIN IMMEDIATE");
    require(fails([&]{require_retained_quota_v1(reopened.db,RetainedKindV1::Timer,"t",actor,1);},"ACTOR_RETAINED_QUOTA_FULL"),"persisted count after reopen");
    require_retained_quota_v1(reopened.db,RetainedKindV1::Timer,"t",actor,0);++checks;
    reopened.sql("ROLLBACK");
    std::cout<<"FORGE_RETAINED_QUOTA_HOST_PASS|checks="<<checks<<"|guest_atto=0\n";
  }catch(...){std::filesystem::remove_all(dir);throw;}
  std::filesystem::remove_all(dir);
}
