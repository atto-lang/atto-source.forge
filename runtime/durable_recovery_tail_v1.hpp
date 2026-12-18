#pragma once
#include <sqlite3.h>
#include <climits>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>
#include <utility>
#include <cstddef>
namespace oresforge::runtime::durable {
struct RecoveryEventV1 { std::uint64_t version; std::uint32_t schema; std::vector<std::uint8_t> payload; };
// Structural tail validation, not cryptographic verification of events newer
// than the verified snapshot. Caller owns the same read transaction as head
// and snapshot verification. Failure returns no partial recovery result.
inline std::vector<RecoveryEventV1> read_recovery_tail_v1(sqlite3* db,const std::string& tenant,const std::string& actor,const std::string& slot,std::uint64_t after,std::uint64_t head){
  if(!db||sqlite3_get_autocommit(db)||sqlite3_txn_state(db,"main")==SQLITE_TXN_NONE)throw std::logic_error("RECOVERY_REQUIRES_TRANSACTION");
  if(after>head||head>INT64_MAX||head-after>256)throw std::invalid_argument("RECOVERY_TAIL_LIMIT");
  struct Stmt{sqlite3_stmt* p=nullptr;~Stmt(){if(p)sqlite3_finalize(p);}} st;
  auto check=[](int rc){if(rc!=SQLITE_OK)throw std::runtime_error("RECOVERY_SQLITE_ERROR");};
  check(sqlite3_prepare_v2(db,"SELECT version,schema,payload FROM durable_events WHERE tenant=? AND actor=? AND slot=? AND version>? ORDER BY version LIMIT ?",-1,&st.p,nullptr));
  auto bind=[&](int n,const std::string& s){check(sqlite3_bind_text(st.p,n,s.data(),static_cast<int>(s.size()),SQLITE_TRANSIENT));};
  bind(1,tenant);bind(2,actor);bind(3,slot);check(sqlite3_bind_int64(st.p,4,static_cast<sqlite3_int64>(after)));check(sqlite3_bind_int64(st.p,5,static_cast<sqlite3_int64>(head-after+1)));
  std::vector<RecoveryEventV1> result;result.reserve(static_cast<std::size_t>(head-after));
  std::uint64_t version=after,total=0;int rc;
  while((rc=sqlite3_step(st.p))==SQLITE_ROW){
    if(version>=head||sqlite3_column_type(st.p,0)!=SQLITE_INTEGER||sqlite3_column_type(st.p,1)!=SQLITE_INTEGER||sqlite3_column_type(st.p,2)!=SQLITE_BLOB)throw std::runtime_error("CORRUPT_RECOVERY_TAIL");
    const auto v=sqlite3_column_int64(st.p,0),schema=sqlite3_column_int64(st.p,1);const auto n=sqlite3_column_bytes(st.p,2);
    if(v<=0||static_cast<std::uint64_t>(v)!=++version||schema<=0||static_cast<std::uint64_t>(schema)>UINT32_MAX||n<0||n>65536)throw std::runtime_error("CORRUPT_RECOVERY_TAIL");
    if(static_cast<std::uint64_t>(n)>1048576-total)throw std::runtime_error("RECOVERY_TAIL_BYTES");
    total+=static_cast<std::uint64_t>(n);
    const auto* p=static_cast<const std::uint8_t*>(sqlite3_column_blob(st.p,2));if(n&&!p)throw std::runtime_error("CORRUPT_RECOVERY_TAIL");
    RecoveryEventV1 row{version,static_cast<std::uint32_t>(schema),{}};if(n)row.payload.assign(p,p+n);result.push_back(std::move(row));
  }
  if(rc!=SQLITE_DONE||version!=head)throw std::runtime_error("INCOMPLETE_RECOVERY_TAIL");
  return result;
}
} // namespace oresforge::runtime::durable
