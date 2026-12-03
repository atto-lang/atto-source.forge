#pragma once
// Trusted-host logical retained BLOB budgets; not SQLite page/file accounting.
#include <sqlite3.h>
#include <cstdint>
#include <stdexcept>
#include <string>
namespace oresforge::runtime::durable {
enum class RetainedBytesV1 { Command, Event, Timer, Outbox, Snapshot };
struct ByteBudgetV1 { std::uint64_t actor,tenant; unsigned actor_rows,tenant_rows; };
inline constexpr ByteBudgetV1 byte_budget_v1(RetainedBytesV1 kind){
  constexpr std::uint64_t MiB=1048576;
  switch(kind){
    case RetainedBytesV1::Command:return {64*MiB,1024*MiB,4096,65536};
    case RetainedBytesV1::Event:return {64*MiB,1024*MiB,16384,262144};
    case RetainedBytesV1::Timer:return {64*MiB,1024*MiB,1024,65536};
    case RetainedBytesV1::Outbox:return {64*MiB,1024*MiB,1024,65536};
    case RetainedBytesV1::Snapshot:return {32*MiB,512*MiB,4096,65536};
  }
  throw std::invalid_argument("INVALID_BYTE_QUOTA_KIND");
}
// Count event bytes in both journal and retained receipt batch. Reserve the
// maximum possible ack size for every retained effect, and a base digest pair
// for every snapshot (including v1). Empty BLOBs cost zero except reservations.
inline bool retained_bytes_scope_fits_v1(sqlite3* db,RetainedBytesV1 kind,
    const std::string& tenant,const std::string* actor){
  if(!db||sqlite3_get_autocommit(db)||sqlite3_txn_state(db,"main")!=SQLITE_TXN_WRITE)
    throw std::logic_error("BYTE_QUOTA_REQUIRES_WRITE_TRANSACTION");
  const auto budget=byte_budget_v1(kind);
  const auto cap=actor?budget.actor:budget.tenant;
  const auto rows=actor?budget.actor_rows:budget.tenant_rows;
  const char* table=nullptr;const char* expr=nullptr;
  switch(kind){
    case RetainedBytesV1::Command:table="durable_command_inbox";expr="CASE WHEN typeof(request)='blob' AND length(request)<=65536 AND typeof(event_batch)='blob' AND length(event_batch)<=1048576 AND typeof(reply)='blob' AND length(reply)<=65536 THEN length(request)+length(event_batch)+length(reply) ELSE -1 END";break;
    case RetainedBytesV1::Event:table="durable_events";expr="CASE WHEN typeof(payload)='blob' AND length(payload)<=65536 THEN length(payload) ELSE -1 END";break;
    case RetainedBytesV1::Timer:
      table="(SELECT t.*,coalesce(r.receipt_bytes,0) AS reserved FROM durable_timers_v1 t LEFT JOIN durable_timer_receipt_reservations_v1 r USING(tenant,actor,slot,timer))";
      expr="CASE WHEN typeof(payload)='blob' AND length(payload)<=65536 AND (event_batch IS NULL OR (typeof(event_batch)='blob' AND length(event_batch)<=1048576)) AND (reply IS NULL OR (typeof(reply)='blob' AND length(reply)<=65536)) AND typeof(reserved)='integer' AND (reserved=0 OR reserved BETWEEN 12 AND 1114112) AND (reserved=0 OR phase<>2 OR coalesce(length(event_batch),0)+coalesce(length(reply),0)<=reserved) THEN length(payload)+CASE WHEN phase IN(0,1) THEN reserved ELSE coalesce(length(event_batch),0)+coalesce(length(reply),0) END ELSE -1 END";break;
    case RetainedBytesV1::Outbox:table="durable_outbox_v1";expr="CASE WHEN typeof(payload)='blob' AND length(payload)<=65536 AND (ack IS NULL OR (typeof(ack)='blob' AND length(ack) BETWEEN 1 AND 4096)) THEN length(payload)+4096 ELSE -1 END";break;
    case RetainedBytesV1::Snapshot:table="durable_snapshots_v1";expr="CASE WHEN typeof(state)='blob' AND length(state)<=1048576 AND typeof(anchor)='blob' AND length(anchor)=32 AND typeof(digest)='blob' AND length(digest)=32 THEN length(state)+128 ELSE -1 END";break;
  }
  const std::string where=actor?" WHERE tenant=?1 AND actor=?2":" WHERE tenant=?1";
  const std::string limit=actor?" LIMIT ?3":" LIMIT ?2";
  std::string q=std::string("SELECT count(*),coalesce(sum(n),0),coalesce(min(n),0) FROM (SELECT ")+expr+" AS n FROM "+table+where;
  if(kind==RetainedBytesV1::Snapshot)q+=" UNION ALL SELECT "+std::string(expr)+" FROM durable_snapshots_v2"+where;
  q+=limit+")";
  struct Stmt{sqlite3_stmt* p=nullptr;~Stmt(){if(p)sqlite3_finalize(p);}} st;
  auto check=[](int rc){if(rc!=SQLITE_OK)throw std::runtime_error("BYTE_QUOTA_SQLITE_ERROR");};
  check(sqlite3_prepare_v2(db,q.c_str(),-1,&st.p,nullptr));
  check(sqlite3_bind_text(st.p,1,tenant.data(),static_cast<int>(tenant.size()),SQLITE_TRANSIENT));
  if(actor)check(sqlite3_bind_text(st.p,2,actor->data(),static_cast<int>(actor->size()),SQLITE_TRANSIENT));
  check(sqlite3_bind_int64(st.p,actor?3:2,static_cast<sqlite3_int64>(rows)+1));
  if(sqlite3_step(st.p)!=SQLITE_ROW)throw std::runtime_error("BYTE_QUOTA_SQLITE_ERROR");
  for(int i=0;i<3;++i)if(sqlite3_column_type(st.p,i)!=SQLITE_INTEGER)throw std::runtime_error("CORRUPT_BYTE_QUOTA");
  const auto n=sqlite3_column_int64(st.p,0),sum=sqlite3_column_int64(st.p,1),min=sqlite3_column_int64(st.p,2);
  if(n<0||sum<0||min<0||sqlite3_step(st.p)!=SQLITE_DONE)throw std::runtime_error("CORRUPT_BYTE_QUOTA");
  return static_cast<std::uint64_t>(n)<=rows&&static_cast<std::uint64_t>(sum)<=cap;
}
inline void require_retained_bytes_v1(sqlite3* db,RetainedBytesV1 kind,const std::string& tenant,const std::string& actor){
  if(!retained_bytes_scope_fits_v1(db,kind,tenant,&actor))throw std::runtime_error("ACTOR_RETAINED_BYTES_FULL");
  if(!retained_bytes_scope_fits_v1(db,kind,tenant,nullptr))throw std::runtime_error("TENANT_RETAINED_BYTES_FULL");
}
} // namespace oresforge::runtime::durable
