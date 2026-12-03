#pragma once
#include "runtime/durable_compaction_progress_v1.hpp"
#include <sqlite3.h>
#include <string>
namespace oresforge::runtime::durable {
// Trusted storage primitive, only after authority, snapshot, receipt,
// manifest and exclusive-range checks. Caller owns BEGIN IMMEDIATE and
// MUST roll back the entire transaction on every exception.
class CompactionRowsV1 final {
  sqlite3* db_;
  const std::string& tenant_;const std::string& actor_;const std::string& slot_;
  struct Statement {
    sqlite3_stmt* s=nullptr;
    explicit Statement(sqlite3* db,const char* q){
      if(sqlite3_prepare_v2(db,q,-1,&s,nullptr)!=SQLITE_OK){if(s)sqlite3_finalize(s);throw std::runtime_error("COMPACTION_SQLITE_ERROR");}
    }
    ~Statement(){sqlite3_finalize(s);}
    Statement(const Statement&)=delete;
    void text(int i,const std::string& v){if(sqlite3_bind_text(s,i,v.data(),static_cast<int>(v.size()),SQLITE_TRANSIENT)!=SQLITE_OK)throw std::runtime_error("COMPACTION_SQLITE_ERROR");}
    void number(int i,std::uint64_t v){if(v>INT64_MAX||sqlite3_bind_int64(s,i,static_cast<sqlite3_int64>(v))!=SQLITE_OK)throw std::runtime_error("COMPACTION_SQLITE_ERROR");}
    void done(){if(sqlite3_step(s)!=SQLITE_DONE)throw std::runtime_error("COMPACTION_SQLITE_ERROR");}
  };
  void require_write()const{
    if(!db_||sqlite3_get_autocommit(db_)||sqlite3_txn_state(db_,"main")!=SQLITE_TXN_WRITE)throw std::logic_error("COMPACTION_REQUIRES_WRITE_TRANSACTION");
  }
  void identity(Statement& s)const{s.text(1,tenant_);s.text(2,actor_);s.text(3,slot_);}
  void changes(int expected)const{if(sqlite3_changes(db_)!=expected)throw std::runtime_error("COMPACTION_ROW_COUNT");}
 public:
  CompactionRowsV1(sqlite3* db,const std::string& t,const std::string& a,const std::string& s):db_(db),tenant_(t),actor_(a),slot_(s){require_write();}
  void erase_turn(const std::string& producer,std::uint64_t seq,std::uint64_t first,unsigned effects){
    require_write();
    if(!seq||seq>INT64_MAX||!first||first>INT64_MAX||effects>16)throw std::invalid_argument("INVALID_COMPACTION_TURN");
    {
      Statement s(db_,"DELETE FROM durable_outbox_v1 WHERE tenant=? AND actor=? AND slot=? AND first_version=? AND ack IS NOT NULL");
      identity(s);s.number(4,first);s.done();changes(static_cast<int>(effects));
    }
    {
      Statement s(db_,"DELETE FROM durable_command_inbox WHERE tenant=? AND actor=? AND slot=? AND op=?");
      identity(s);s.text(4,"@seq:"+producer+":"+std::to_string(seq));s.done();changes(1);
    }
    {
      Statement s(db_,"DELETE FROM durable_producer_turns_v1 WHERE tenant=? AND actor=? AND slot=? AND producer=? AND sequence=?");
      identity(s);s.text(4,producer);s.number(5,seq);s.done();changes(1);
    }
  }
  void advance(const std::string& producer,std::uint64_t before,std::uint64_t through){
    require_write();
    if(through<=before||through>INT64_MAX||through-before>32)throw std::invalid_argument("INVALID_COMPACTION_CURSOR");
    // Insert only on the initial boundary. Missing noninitial cursor fails.
    if(before==0){
      Statement s(db_,"INSERT INTO durable_producer_compaction_v1 VALUES(?,?,?,?,?)");
      identity(s);s.text(4,producer);s.number(5,through);s.done();changes(1);
    }else{
      Statement s(db_,"UPDATE durable_producer_compaction_v1 SET through=?5 WHERE tenant=?1 AND actor=?2 AND slot=?3 AND producer=?4 AND through=?6");
      identity(s);s.text(4,producer);s.number(5,through);s.number(6,before);s.done();changes(1);
    }
  }
};
} // namespace oresforge::runtime::durable
