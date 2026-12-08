#pragma once
// Trusted SQLite host helper. Call inside the same BEGIN IMMEDIATE transaction
// as the proposed inserts. It does not reserve storage independently.
#include <sqlite3.h>
#include <cstdint>
#include <stdexcept>
#include <string>
namespace oresforge::runtime::durable {
enum class RetainedKindV1 { Command, Event, Timer, Outbox, Producer };
struct RetainedLimitV1 { std::uint64_t actor,tenant; };
inline constexpr RetainedLimitV1 retained_limit_v1(RetainedKindV1 kind){
  switch(kind){
    case RetainedKindV1::Command:return {4096,65536};
    case RetainedKindV1::Event:return {16384,262144};
    case RetainedKindV1::Timer:return {1024,65536};
    case RetainedKindV1::Outbox:return {1024,65536};
    case RetainedKindV1::Producer:return {128,8192};
  }
  return {0,0};
}
inline const char* retained_table_v1(RetainedKindV1 kind){
  switch(kind){
    case RetainedKindV1::Command:return "durable_command_inbox";
    case RetainedKindV1::Event:return "durable_events";
    case RetainedKindV1::Timer:return "durable_timers_v1";
    case RetainedKindV1::Outbox:return "durable_outbox_v1";
    case RetainedKindV1::Producer:return "durable_producers_v1";
  }
  throw std::invalid_argument("INVALID_RETAINED_KIND");
}
// Bounded index-prefix count. Never build a query from guest identifiers.
// Counting only up to remaining allowance + 1 avoids unbounded scans of
// preexisting over-quota databases. Exact count below that threshold.
inline bool retained_scope_fits_v1(sqlite3* db,RetainedKindV1 kind,
    const std::string& tenant,const std::string* actor,
    std::uint64_t cap,std::uint64_t added){
  if(!db||sqlite3_get_autocommit(db)!=0||
     sqlite3_txn_state(db,"main")!=SQLITE_TXN_WRITE)
    throw std::logic_error("RETAINED_QUOTA_REQUIRES_WRITE_TRANSACTION");
  if(added==0)return true;
  if(added>cap||cap>262144)return false;
  const auto remaining=cap-added;
  const std::string q=std::string("SELECT count(*) FROM (SELECT 1 FROM ")+
    retained_table_v1(kind)+(actor?" WHERE tenant=? AND actor=? LIMIT ?)":" WHERE tenant=? LIMIT ?)");
  struct Stmt {
    sqlite3_stmt* p=nullptr;
    ~Stmt(){if(p)sqlite3_finalize(p);}
  } st;
  auto check=[](int rc){if(rc!=SQLITE_OK)throw std::runtime_error("RETAINED_QUOTA_SQLITE_ERROR");};
  check(sqlite3_prepare_v2(db,q.c_str(),-1,&st.p,nullptr));
  check(sqlite3_bind_text(st.p,1,tenant.c_str(),-1,SQLITE_TRANSIENT));
  if(actor)check(sqlite3_bind_text(st.p,2,actor->c_str(),-1,SQLITE_TRANSIENT));
  check(sqlite3_bind_int64(st.p,actor?3:2,static_cast<sqlite3_int64>(remaining+1)));
  if(sqlite3_step(st.p)!=SQLITE_ROW||sqlite3_column_type(st.p,0)!=SQLITE_INTEGER)
    throw std::runtime_error("RETAINED_QUOTA_SQLITE_ERROR");
  const auto count=sqlite3_column_int64(st.p,0);
  if(count<0||sqlite3_step(st.p)!=SQLITE_DONE)
    throw std::runtime_error("RETAINED_QUOTA_SQLITE_ERROR");
  return static_cast<std::uint64_t>(count)<=remaining;
}
inline void require_retained_quota_v1(sqlite3* db,RetainedKindV1 kind,
    const std::string& tenant,const std::string& actor,std::uint64_t added){
  if(added==0)return;
  const auto limit=retained_limit_v1(kind);
  if(!retained_scope_fits_v1(db,kind,tenant,&actor,limit.actor,added))
    throw std::runtime_error("ACTOR_RETAINED_QUOTA_FULL");
  if(!retained_scope_fits_v1(db,kind,tenant,nullptr,limit.tenant,added))
    throw std::runtime_error("TENANT_RETAINED_QUOTA_FULL");
}
} // namespace oresforge::runtime::durable
