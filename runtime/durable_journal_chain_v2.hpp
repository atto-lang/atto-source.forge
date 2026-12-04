#pragma once
#include "runtime/durable_snapshot_v1.hpp"
#include <climits>
namespace oresforge::runtime::durable {
struct JournalBaseV2 { std::uint64_t version=0; SnapshotDigestV1 anchor{}; };
inline void journal_scope_v2(SnapshotHashV1& h,std::string_view t,std::string_view a,std::string_view s,std::string_view line){
  if(!snapshot_key_v1(t)||!snapshot_key_v1(a)||!snapshot_key_v1(s)||!snapshot_key_v1(line))throw std::invalid_argument("INVALID_JOURNAL_SCOPE");
  h.field(t);h.field(a);h.field(s);h.field(line);
}
inline SnapshotDigestV1 journal_genesis_v2(std::string_view t,std::string_view a,std::string_view s,std::string_view line){
  SnapshotHashV1 h("atto.durable.journal.genesis.v2");journal_scope_v2(h,t,a,s,line);return h.finish();
}
inline SnapshotDigestV1 journal_base_digest_v2(std::string_view t,std::string_view a,std::string_view s,std::string_view line,const JournalBaseV2& base){
  if(base.version>INT64_MAX)throw std::invalid_argument("INVALID_JOURNAL_BASE");
  SnapshotHashV1 h("atto.durable.journal.base.v2");journal_scope_v2(h,t,a,s,line);h.number(base.version);h.bytes(base.anchor.data(),base.anchor.size());return h.finish();
}
inline SnapshotDigestV1 journal_extend_v2(sqlite3* db,std::string_view t,std::string_view a,std::string_view s,std::string_view line,JournalBaseV2 base,std::uint64_t through){
  if(!db||sqlite3_txn_state(db,"main")==SQLITE_TXN_NONE)throw std::logic_error("JOURNAL_REQUIRES_TRANSACTION");
  const auto genesis=journal_genesis_v2(t,a,s,line);
  if(base.version>through||through>INT64_MAX||through-base.version>snapshot_max_events_v1||(!base.version&&base.anchor!=genesis))throw std::invalid_argument("INVALID_JOURNAL_RANGE");
  struct Stmt{sqlite3_stmt* p=nullptr;~Stmt(){if(p)sqlite3_finalize(p);}} st;
  auto check=[](int rc){if(rc!=SQLITE_OK)throw std::runtime_error("JOURNAL_SQLITE_ERROR");};
  check(sqlite3_prepare_v2(db,"SELECT version,schema,payload FROM durable_events WHERE tenant=? AND actor=? AND slot=? AND version>? AND version<=? ORDER BY version LIMIT ?",-1,&st.p,nullptr));
  auto bind=[&](int i,std::string_view key){check(sqlite3_bind_text(st.p,i,key.data(),static_cast<int>(key.size()),SQLITE_TRANSIENT));};
  bind(1,t);bind(2,a);bind(3,s);check(sqlite3_bind_int64(st.p,4,static_cast<sqlite3_int64>(base.version)));check(sqlite3_bind_int64(st.p,5,static_cast<sqlite3_int64>(through)));check(sqlite3_bind_int64(st.p,6,static_cast<sqlite3_int64>(through-base.version+1)));
  auto v=base.version;std::uint64_t total=0;int rc;
  while((rc=sqlite3_step(st.p))==SQLITE_ROW){
    if(sqlite3_column_type(st.p,0)!=SQLITE_INTEGER||sqlite3_column_type(st.p,1)!=SQLITE_INTEGER||sqlite3_column_type(st.p,2)!=SQLITE_BLOB)throw std::runtime_error("CORRUPT_JOURNAL_CHAIN");
    const auto version=sqlite3_column_int64(st.p,0),schema=sqlite3_column_int64(st.p,1);const int size=sqlite3_column_bytes(st.p,2);
    if(v>=through||version<=0||static_cast<std::uint64_t>(version)!=++v||schema<=0||static_cast<std::uint64_t>(schema)>UINT32_MAX||size<0||size>65536)throw std::runtime_error("CORRUPT_JOURNAL_CHAIN");
    const auto n=static_cast<std::uint64_t>(size);if(n>snapshot_max_journal_bytes_v1-total)throw std::runtime_error("JOURNAL_CHAIN_WORK_LIMIT");total+=n;
    const auto* p=sqlite3_column_blob(st.p,2);if(n&&!p)throw std::runtime_error("CORRUPT_JOURNAL_CHAIN");
    SnapshotHashV1 h("atto.durable.journal.event.v2");h.bytes(base.anchor.data(),base.anchor.size());h.number(v);h.number(static_cast<std::uint64_t>(schema));h.number(n);h.bytes(p,static_cast<std::size_t>(n));base.anchor=h.finish();
  }
  if(rc!=SQLITE_DONE||v!=through)throw std::runtime_error("INCOMPLETE_JOURNAL_CHAIN");
  return base.anchor;
}
inline SnapshotDigestV1 snapshot_digest_v2(std::string_view t,std::string_view a,std::string_view s,std::string_view line,std::uint64_t v,std::uint32_t schema,const SnapshotDigestV1& anchor,const std::vector<std::uint8_t>& state){
  if(!v||v>INT64_MAX||!schema||state.size()>snapshot_max_bytes_v1)throw std::invalid_argument("INVALID_SNAPSHOT_V2");
  SnapshotHashV1 h("atto.durable.snapshot.v2");journal_scope_v2(h,t,a,s,line);h.number(v);h.number(schema);h.bytes(anchor.data(),anchor.size());h.field(state);return h.finish();
}
} // namespace oresforge::runtime::durable
