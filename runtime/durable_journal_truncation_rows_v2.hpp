#pragma once
#include "runtime/durable_journal_chain_v2.hpp"
#include <string>
namespace oresforge::runtime::durable {
// Caller validates snapshot, receipt references and current authority, and
// owns the enclosing write transaction. Every exception requires rollback.
inline void journal_truncate_rows_v2(sqlite3* db,const std::string& t,const std::string& a,const std::string& s,const std::string& line,std::uint64_t before,const JournalBaseV2& next){
  if(!db||sqlite3_get_autocommit(db)||sqlite3_txn_state(db,"main")!=SQLITE_TXN_WRITE)throw std::logic_error("JOURNAL_TRUNCATION_REQUIRES_WRITE");
  if(next.version<=before||next.version>INT64_MAX||next.version-before>256)throw std::invalid_argument("INVALID_JOURNAL_TRUNCATION");
  const auto digest=journal_base_digest_v2(t,a,s,line,next);
  struct Statement{
    sqlite3_stmt* p=nullptr;
    explicit Statement(sqlite3* d,const char* q){if(sqlite3_prepare_v2(d,q,-1,&p,nullptr)!=SQLITE_OK){if(p)sqlite3_finalize(p);throw std::runtime_error("JOURNAL_TRUNCATION_SQLITE_ERROR");}}
    ~Statement(){sqlite3_finalize(p);}
    void check(int rc){if(rc!=SQLITE_OK)throw std::runtime_error("JOURNAL_TRUNCATION_SQLITE_ERROR");}
    void text(int i,const std::string& v){check(sqlite3_bind_text(p,i,v.data(),static_cast<int>(v.size()),SQLITE_TRANSIENT));}
    void num(int i,std::uint64_t n){check(sqlite3_bind_int64(p,i,static_cast<sqlite3_int64>(n)));}
    void blob(int i,const SnapshotDigestV1& d){check(sqlite3_bind_blob(p,i,d.data(),static_cast<int>(d.size()),SQLITE_TRANSIENT));}
    void done(){if(sqlite3_step(p)!=SQLITE_DONE)throw std::runtime_error("JOURNAL_TRUNCATION_SQLITE_ERROR");}
  };
  auto bind=[&](Statement& q){q.text(1,t);q.text(2,a);q.text(3,s);};
  {
    Statement q(db,"DELETE FROM durable_events WHERE tenant=? AND actor=? AND slot=? AND version>? AND version<=?");
    bind(q);q.num(4,before);q.num(5,next.version);q.done();
    if(sqlite3_changes(db)!=static_cast<int>(next.version-before))throw std::runtime_error("JOURNAL_TRUNCATION_ROW_COUNT");
  }
  {
    Statement q(db,"UPDATE durable_journal_base_v2 SET version=?5,anchor=?6,digest=?7 WHERE tenant=?1 AND actor=?2 AND slot=?3 AND timeline=?4 AND version=?8");
    bind(q);q.text(4,line);q.num(5,next.version);q.blob(6,next.anchor);q.blob(7,digest);q.num(8,before);q.done();
    if(sqlite3_changes(db)!=1)throw std::runtime_error("JOURNAL_TRUNCATION_CONFLICT");
  }
}
} // namespace oresforge::runtime::durable
