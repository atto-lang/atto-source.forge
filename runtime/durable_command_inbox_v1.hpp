#pragma once
// Trusted host SQLite WAL/FULL inbox; NEVER guest-facing or a compiler proof.
// The matching Java/LLVM path uses the same big-endian batch framing.
#include <sqlite3.h>
#include "runtime/durable_retention_quota_v1.hpp"
#include "runtime/durable_retained_bytes_v1.hpp"
#include "runtime/durable_journal_truncation_rows_v2.hpp"
#include "runtime/durable_recovery_tail_v1.hpp"
#include "runtime/durable_producer_progress_v1.hpp"
#include "runtime/durable_compaction_rows_v1.hpp"
#include <cstdint>
#include <climits>
#include <cstring>
#include <algorithm>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace oresforge::runtime::durable {
struct Event { std::uint32_t schema; std::vector<std::uint8_t> bytes; };
struct Receipt {
  std::uint64_t first_version, last_version;
  std::vector<std::uint8_t> reply;
  bool duplicate;
};
struct Identity { std::string tenant, actor, slot; };
// Trusted supervisor metadata, not a guest capability.
struct ActivationGeneration { std::uint64_t epoch=0,generation=0; bool active=false; };
struct OutboxEffect { std::string destination; std::vector<std::uint8_t> payload; };
struct OutboxId { std::uint64_t first_version; unsigned ordinal; };
struct OutboxItem { OutboxId id; OutboxEffect effect; };
enum class OutboxAck { Recorded, Duplicate };
struct ProducerDecisionV1 { ProducerAdmissionV1 status; std::optional<Receipt> receipt; };
struct DurableSnapshotV1 {
  std::string timeline;
  std::uint64_t version;
  std::uint32_t schema;
  SnapshotDigestV1 anchor,digest;
  std::vector<std::uint8_t> state;
};

struct DurableRecoveryBundleV1 {
  std::uint64_t head;
  std::optional<DurableSnapshotV1> snapshot;
  std::vector<RecoveryEventV1> tail;
};

class SqliteCommandInbox final {
  sqlite3* db_=nullptr;
  std::mutex mutex_;
  static void check(int result) {
    if(result!=SQLITE_OK && result!=SQLITE_DONE && result!=SQLITE_ROW)
      throw std::runtime_error("SQLITE_COMMAND_OUTCOME_UNKNOWN");
  }
  class Statement final {
   public:
    sqlite3_stmt* value=nullptr;
    Statement(sqlite3* db,const char* sql) {check(sqlite3_prepare_v2(db,sql,-1,&value,nullptr));}
    ~Statement(){if(value)sqlite3_finalize(value);}
    Statement(const Statement&)=delete;
    Statement& operator=(const Statement&)=delete;
    void text(int n,const std::string& s){check(sqlite3_bind_text(value,n,s.data(),static_cast<int>(s.size()),SQLITE_TRANSIENT));}
    void integer(int n,std::uint64_t v){if(v>INT64_MAX)throw std::invalid_argument("VERSION_EXHAUSTED");check(sqlite3_bind_int64(value,n,static_cast<sqlite3_int64>(v)));}
    void blob(int n,const std::vector<std::uint8_t>& b){check(sqlite3_bind_blob(value,n,b.empty()?static_cast<const void*>(""):b.data(),static_cast<int>(b.size()),SQLITE_TRANSIENT));}
    int step(){int rc=sqlite3_step(value);check(rc);return rc;}
  };
  void sql(const char* statement){check(sqlite3_exec(db_,statement,nullptr,nullptr,nullptr));}
  void rollback() noexcept {sqlite3_exec(db_,"ROLLBACK",nullptr,nullptr,nullptr);}
  static bool id_ok(const std::string& text){
    if(text.empty()||text.size()>128)return false;
    for(unsigned char c:text)
      if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'))return false;
    return true;
  }
  static void verify_id(const Identity& id,const std::string& op){
    if(!id_ok(id.tenant)||!id_ok(id.actor)||!id_ok(id.slot)||!id_ok(op))
      throw std::invalid_argument("INVALID_COMMAND_IDENTITY");
  }
  static void bind_identity(Statement& s,const Identity& id){
    s.text(1,id.tenant);s.text(2,id.actor);s.text(3,id.slot);
  }
  static std::vector<std::uint8_t> owned(sqlite3_stmt* st,int col,std::size_t maximum){
    if(sqlite3_column_type(st,col)!=SQLITE_BLOB)throw std::runtime_error("CORRUPT_COMMAND_RECORD");
    const int n=sqlite3_column_bytes(st,col);
    if(n<0||static_cast<std::size_t>(n)>maximum)
      throw std::runtime_error("CORRUPT_COMMAND_RECORD");
    const auto* p=static_cast<const std::uint8_t*>(sqlite3_column_blob(st,col));
    if(n==0)return {};
    if(!p)throw std::runtime_error("CORRUPT_COMMAND_RECORD");
    return {p,p+n};
  }
  static void put32(std::vector<std::uint8_t>& out,std::uint32_t v){
    for(int shift=24;shift>=0;shift-=8)out.push_back(static_cast<std::uint8_t>(v>>shift));
  }
  static std::uint32_t take32(const std::vector<std::uint8_t>& b,std::size_t& pos){
    if(pos>b.size()||b.size()-pos<4)throw std::runtime_error("CORRUPT_COMMAND_BATCH");
    std::uint32_t n=0;
    for(int i=0;i<4;++i)n=(n<<8)|b[pos++];
    return n;
  }
  static std::vector<std::uint8_t> encode(const std::vector<Event>& events){
    if(events.empty()||events.size()>256)throw std::invalid_argument("INVALID_EVENT_COUNT");
    std::vector<std::uint8_t> result; result.reserve(1024);
    put32(result,static_cast<std::uint32_t>(events.size()));
    for(const auto& event:events){
      if(event.schema==0||event.bytes.size()>65536||result.size()+8+event.bytes.size()>1048576)
        throw std::invalid_argument("INVALID_EVENT_BATCH");
      put32(result,event.schema);put32(result,static_cast<std::uint32_t>(event.bytes.size()));
      result.insert(result.end(),event.bytes.begin(),event.bytes.end());
    }
    return result;
  }
  static std::vector<Event> decode(const std::vector<std::uint8_t>& bytes){
    if(bytes.size()<12||bytes.size()>1048576)throw std::runtime_error("CORRUPT_COMMAND_BATCH");
    std::size_t pos=0;const auto count=take32(bytes,pos);
    if(count<1||count>256)throw std::runtime_error("CORRUPT_COMMAND_BATCH");
    std::vector<Event> result; result.reserve(count);
    for(std::uint32_t i=0;i<count;++i){
      const auto schema=take32(bytes,pos),n=take32(bytes,pos);
      if(schema==0||n>65536||pos>bytes.size()||n>bytes.size()-pos)
        throw std::runtime_error("CORRUPT_COMMAND_BATCH");
      result.push_back({schema,{bytes.begin()+static_cast<std::ptrdiff_t>(pos),bytes.begin()+static_cast<std::ptrdiff_t>(pos+n)}});
      pos+=n;
    }
    if(pos!=bytes.size())throw std::runtime_error("CORRUPT_COMMAND_BATCH");
    return result;
  }
  std::uint64_t epoch(const Identity& id){
    Statement s(db_,"SELECT epoch FROM durable_fences WHERE tenant=? AND actor=?");
    s.text(1,id.tenant);s.text(2,id.actor);
    if(s.step()==SQLITE_DONE)return 0;
    if(sqlite3_column_type(s.value,0)!=SQLITE_INTEGER)throw std::runtime_error("CORRUPT_FENCE");
    const auto n=sqlite3_column_int64(s.value,0);
    if(n<1)throw std::runtime_error("CORRUPT_FENCE");
    return static_cast<std::uint64_t>(n);
  }
  ActivationGeneration generation_record(const Identity& id){
    Statement s(db_,"SELECT epoch,generation,active FROM durable_activation_generations_v1 WHERE tenant=? AND actor=?");
    s.text(1,id.tenant);s.text(2,id.actor);
    if(s.step()==SQLITE_DONE)return {};
    for(int i=0;i<3;++i)if(sqlite3_column_type(s.value,i)!=SQLITE_INTEGER)
      throw std::runtime_error("CORRUPT_ACTIVATION_GENERATION");
    const auto e=sqlite3_column_int64(s.value,0),g=sqlite3_column_int64(s.value,1),a=sqlite3_column_int64(s.value,2);
    if(e<=0||g<=0||(a!=0&&a!=1))throw std::runtime_error("CORRUPT_ACTIVATION_GENERATION");
    return {static_cast<std::uint64_t>(e),static_cast<std::uint64_t>(g),a==1};
  }
  ActivationGeneration generation_at(const Identity& id,std::uint64_t current){
    if(current==0||current>INT64_MAX||epoch(id)!=current)throw std::runtime_error("STALE_EPOCH");
    auto g=generation_record(id);
    if(g.epoch>current)throw std::runtime_error("CORRUPT_ACTIVATION_GENERATION");
    if(g.epoch!=current)g.active=false; // placement change invalidates prior activation
    return g;
  }
  void authority_fence(const Identity& id,std::uint64_t current,std::uint64_t generation){
    const auto g=generation_at(id,current);
    // One-way enrollment. Epoch-only legacy calls are never admitted again,
    // including while retired or after a placement epoch change.
    if(g.generation==0){if(generation==0)return;}
    else if(g.active&&g.generation==generation)return;
    throw std::runtime_error("STALE_ACTIVATION_GENERATION");
  }
  std::uint64_t version(const Identity& id){
    Statement s(db_,"SELECT version FROM durable_head WHERE tenant=? AND actor=? AND slot=?");
    bind_identity(s,id);
    if(s.step()==SQLITE_DONE)return 0;
    if(sqlite3_column_type(s.value,0)!=SQLITE_INTEGER)throw std::runtime_error("CORRUPT_HEAD");
    const auto n=sqlite3_column_int64(s.value,0);
    if(n<0)throw std::runtime_error("CORRUPT_HEAD");
    return static_cast<std::uint64_t>(n);
  }
  // Retained rows (including acknowledgements) bound storage, not just
  // pending work. Do not delete tombstones until a retention protocol exists.
  void append_outbox(const Identity& id,std::uint64_t first,const std::vector<OutboxEffect>& effects,std::uint64_t generation){
    if(effects.empty())return;
    if(generation==0||effects.size()>16)throw std::invalid_argument("INVALID_OUTBOX_LIMIT");
    std::size_t total=0;
    for(const auto& e:effects){
      if(!id_ok(e.destination)||e.payload.size()>65536||total>1048576-e.payload.size())
        throw std::invalid_argument("INVALID_OUTBOX_EFFECT");
      total+=e.payload.size();
    }
    {
      Statement s(db_,"SELECT count(*) FROM durable_outbox_v1 WHERE tenant=? AND actor=? AND slot=?");
      bind_identity(s,id);
      if(s.step()!=SQLITE_ROW)throw std::runtime_error("CORRUPT_OUTBOX");
      const auto n=sqlite3_column_int64(s.value,0);
      if(n<0||n>256)throw std::runtime_error("CORRUPT_OUTBOX");
      if(effects.size()>256-static_cast<std::size_t>(n))throw std::runtime_error("OUTBOX_FULL");
    }
    require_retained_quota_v1(db_,RetainedKindV1::Outbox,id.tenant,id.actor,effects.size());
    Statement s(db_,"INSERT INTO durable_outbox_v1(tenant,actor,slot,first_version,ordinal,destination,payload,ack) VALUES(?,?,?,?,?,?,?,NULL)");
    for(unsigned i=0;i<effects.size();++i){
      check(sqlite3_reset(s.value));check(sqlite3_clear_bindings(s.value));
      bind_identity(s,id);s.integer(4,first);s.integer(5,i);s.text(6,effects[i].destination);s.blob(7,effects[i].payload);s.step();
    }
  }
  std::optional<Receipt> lookup(const Identity& id,std::uint64_t current_epoch,
                                const std::string& op,const std::vector<std::uint8_t>& request){
    Statement s(db_,"SELECT epoch,expected,request,first_version,last_version,event_batch,reply "
                    "FROM durable_command_inbox WHERE tenant=? AND actor=? AND slot=? AND op=?");
    bind_identity(s,id);s.text(4,op);
    if(s.step()==SQLITE_DONE)return std::nullopt;
    if(sqlite3_column_type(s.value,0)!=SQLITE_INTEGER||sqlite3_column_type(s.value,1)!=SQLITE_INTEGER||
       sqlite3_column_type(s.value,3)!=SQLITE_INTEGER||sqlite3_column_type(s.value,4)!=SQLITE_INTEGER)
      throw std::runtime_error("OP_ID_CONFLICT");
    const auto origin=sqlite3_column_int64(s.value,0);
    const auto expected=sqlite3_column_int64(s.value,1);
    const auto first=sqlite3_column_int64(s.value,3);
    const auto last=sqlite3_column_int64(s.value,4);
    if(origin<=0||static_cast<std::uint64_t>(origin)>current_epoch||expected<0||
       expected>=INT64_MAX||first!=expected+1||last<first||last-first>=256||
       static_cast<std::uint64_t>(last)>version(id))
      throw std::runtime_error("OP_ID_CONFLICT");
    const auto saved_request=owned(s.value,2,65536);
    if(saved_request!=request)throw std::runtime_error("OP_ID_CONFLICT");
    const auto batch=decode(owned(s.value,5,1048576));
    const auto reply=owned(s.value,6,65536);
    if(batch.size()!=static_cast<std::size_t>(last-first+1))
      throw std::runtime_error("CORRUPT_COMMAND_BATCH");
    Statement events(db_,"SELECT version,schema,payload FROM durable_events "
                         "WHERE tenant=? AND actor=? AND slot=? AND version>=? AND version<=? "
                         "ORDER BY version ASC");
    bind_identity(events,id);events.integer(4,static_cast<std::uint64_t>(first));
    events.integer(5,static_cast<std::uint64_t>(last));
    for(std::size_t i=0;i<batch.size();++i){
      if(events.step()!=SQLITE_ROW||
         sqlite3_column_type(events.value,0)!=SQLITE_INTEGER||sqlite3_column_type(events.value,1)!=SQLITE_INTEGER||
         sqlite3_column_int64(events.value,0)!=first+static_cast<sqlite3_int64>(i)||
         sqlite3_column_int64(events.value,1)!=static_cast<sqlite3_int64>(batch[i].schema)||
         owned(events.value,2,65536)!=batch[i].bytes)
        throw std::runtime_error("INCOMPLETE_COMMAND_JOURNAL");
    }
    if(events.step()!=SQLITE_DONE)throw std::runtime_error("INCOMPLETE_COMMAND_JOURNAL");
    return Receipt{static_cast<std::uint64_t>(first),static_cast<std::uint64_t>(last),reply,true};
  }
 public:
  explicit SqliteCommandInbox(const std::string& trusted_path){
    if(trusted_path.empty()||trusted_path==":memory:"||trusted_path.rfind("file:",0)==0||trusted_path[0]!='/')
      throw std::invalid_argument("TRUSTED_ABSOLUTE_DATABASE_PATH_REQUIRED");
    if(sqlite3_open_v2(trusted_path.c_str(),&db_,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE|SQLITE_OPEN_FULLMUTEX,nullptr)!=SQLITE_OK){
      if(db_){sqlite3_close(db_);db_=nullptr;}throw std::runtime_error("SQLITE_OPEN_FAILED");
    }
    try {
      sql("PRAGMA busy_timeout=5000");
      Statement wal(db_,"PRAGMA journal_mode=WAL");
      if(wal.step()!=SQLITE_ROW||std::string(reinterpret_cast<const char*>(sqlite3_column_text(wal.value,0)))!="wal")
        throw std::runtime_error("SQLITE_WAL_UNAVAILABLE");
      sql("PRAGMA synchronous=FULL");
      sql("CREATE TABLE IF NOT EXISTS durable_fences(tenant TEXT NOT NULL,actor TEXT NOT NULL,epoch INTEGER NOT NULL,PRIMARY KEY(tenant,actor))");
      sql("CREATE TABLE IF NOT EXISTS durable_activation_generations_v1(tenant TEXT NOT NULL,actor TEXT NOT NULL,epoch INTEGER NOT NULL CHECK(epoch>0),generation INTEGER NOT NULL CHECK(generation>0),active INTEGER NOT NULL CHECK(active IN (0,1)),PRIMARY KEY(tenant,actor)) STRICT");
      sql("CREATE TABLE IF NOT EXISTS durable_head(tenant TEXT NOT NULL,actor TEXT NOT NULL,slot TEXT NOT NULL,version INTEGER NOT NULL,PRIMARY KEY(tenant,actor,slot))");
      sql("CREATE TABLE IF NOT EXISTS durable_events(tenant TEXT NOT NULL,actor TEXT NOT NULL,slot TEXT NOT NULL,version INTEGER NOT NULL,schema INTEGER NOT NULL,payload BLOB NOT NULL,PRIMARY KEY(tenant,actor,slot,version))");
      sql("CREATE TABLE IF NOT EXISTS durable_command_inbox(tenant TEXT NOT NULL,actor TEXT NOT NULL,slot TEXT NOT NULL,op TEXT NOT NULL,epoch INTEGER NOT NULL,expected INTEGER NOT NULL,request BLOB NOT NULL,first_version INTEGER NOT NULL,last_version INTEGER NOT NULL,event_batch BLOB NOT NULL,reply BLOB NOT NULL,PRIMARY KEY(tenant,actor,slot,op))");
      sql("CREATE TABLE IF NOT EXISTS durable_timers_v1(tenant TEXT NOT NULL,actor TEXT NOT NULL,slot TEXT NOT NULL,timer TEXT NOT NULL,due INTEGER NOT NULL CHECK(due>=0),payload BLOB NOT NULL CHECK(length(payload)<=65536),phase INTEGER NOT NULL CHECK(phase BETWEEN 0 AND 3),first_version INTEGER,last_version INTEGER,event_batch BLOB,reply BLOB,PRIMARY KEY(tenant,actor,slot,timer)) STRICT");
      sql("CREATE TABLE IF NOT EXISTS durable_timer_receipt_reservations_v1(tenant TEXT NOT NULL,actor TEXT NOT NULL,slot TEXT NOT NULL,timer TEXT NOT NULL,receipt_bytes INTEGER NOT NULL CHECK(receipt_bytes BETWEEN 12 AND 1114112),PRIMARY KEY(tenant,actor,slot,timer)) STRICT");
      sql("CREATE TABLE IF NOT EXISTS durable_outbox_v1(tenant TEXT NOT NULL,actor TEXT NOT NULL,slot TEXT NOT NULL,first_version INTEGER NOT NULL CHECK(first_version>0),ordinal INTEGER NOT NULL CHECK(ordinal BETWEEN 0 AND 15),destination TEXT NOT NULL CHECK(length(destination) BETWEEN 1 AND 128),payload BLOB NOT NULL CHECK(length(payload)<=65536),ack BLOB CHECK(ack IS NULL OR length(ack) BETWEEN 1 AND 4096),PRIMARY KEY(tenant,actor,slot,first_version,ordinal)) STRICT");
      sql("CREATE TABLE IF NOT EXISTS durable_producers_v1(tenant TEXT NOT NULL,actor TEXT NOT NULL,slot TEXT NOT NULL,producer TEXT NOT NULL,timeline TEXT NOT NULL,accepted INTEGER NOT NULL CHECK(accepted>=0),settled INTEGER NOT NULL CHECK(settled>=0 AND settled<=accepted),PRIMARY KEY(tenant,actor,slot,producer)) STRICT");
      sql("CREATE TABLE IF NOT EXISTS durable_producer_turns_v1(tenant TEXT NOT NULL,actor TEXT NOT NULL,slot TEXT NOT NULL,producer TEXT NOT NULL,sequence INTEGER NOT NULL CHECK(sequence>0),first_version INTEGER NOT NULL CHECK(first_version>0),last_version INTEGER NOT NULL CHECK(last_version>=first_version),effects INTEGER NOT NULL CHECK(effects BETWEEN 0 AND 16),PRIMARY KEY(tenant,actor,slot,producer,sequence)) STRICT");
      sql("CREATE TABLE IF NOT EXISTS durable_producer_compaction_v1(tenant TEXT NOT NULL,actor TEXT NOT NULL,slot TEXT NOT NULL,producer TEXT NOT NULL,through INTEGER NOT NULL CHECK(through>0),PRIMARY KEY(tenant,actor,slot,producer)) STRICT");
      sql("CREATE TABLE IF NOT EXISTS durable_journal_base_v2(tenant TEXT NOT NULL,actor TEXT NOT NULL,slot TEXT NOT NULL,timeline TEXT NOT NULL,version INTEGER NOT NULL CHECK(version>=0),anchor BLOB NOT NULL CHECK(length(anchor)=32),digest BLOB NOT NULL CHECK(length(digest)=32),PRIMARY KEY(tenant,actor,slot)) STRICT");
      sql("CREATE TABLE IF NOT EXISTS durable_snapshots_v2(tenant TEXT NOT NULL,actor TEXT NOT NULL,slot TEXT NOT NULL,timeline TEXT NOT NULL,version INTEGER NOT NULL CHECK(version>0),schema INTEGER NOT NULL CHECK(schema BETWEEN 1 AND 4294967295),anchor BLOB NOT NULL CHECK(length(anchor)=32),digest BLOB NOT NULL CHECK(length(digest)=32),state BLOB NOT NULL CHECK(length(state)<=1048576),PRIMARY KEY(tenant,actor,slot)) STRICT");
      sql("CREATE TABLE IF NOT EXISTS durable_snapshots_v1(tenant TEXT NOT NULL,actor TEXT NOT NULL,slot TEXT NOT NULL,timeline TEXT NOT NULL,version INTEGER NOT NULL CHECK(version BETWEEN 1 AND 16384),schema INTEGER NOT NULL CHECK(schema BETWEEN 1 AND 4294967295),anchor BLOB NOT NULL CHECK(length(anchor)=32),digest BLOB NOT NULL CHECK(length(digest)=32),state BLOB NOT NULL CHECK(length(state)<=1048576),PRIMARY KEY(tenant,actor,slot)) STRICT");
      sql("CREATE INDEX IF NOT EXISTS durable_outbox_pending_v1 ON durable_outbox_v1(tenant,actor,slot,first_version,ordinal) WHERE ack IS NULL");
      sql("CREATE INDEX IF NOT EXISTS durable_timers_live_v1 ON durable_timers_v1(tenant,actor,slot,timer) WHERE phase IN (0,1)");
      sql("CREATE INDEX IF NOT EXISTS durable_timers_slot_due_v1 ON durable_timers_v1(tenant,actor,slot,phase,due,timer)");
    } catch(...){sqlite3_close(db_);db_=nullptr;throw;}
  }
  ~SqliteCommandInbox(){if(db_)sqlite3_close(db_);}
  SqliteCommandInbox(const SqliteCommandInbox&)=delete;
  SqliteCommandInbox& operator=(const SqliteCommandInbox&)=delete;
  void grant_epoch(const std::string& tenant,const std::string& actor,std::uint64_t next){
    verify_id({tenant,actor,"main"},"valid");
    if(next==0||next>INT64_MAX)throw std::invalid_argument("INVALID_EPOCH");
    std::lock_guard<std::mutex> held(mutex_);sql("BEGIN IMMEDIATE");
    try {
      auto before=epoch({tenant,actor,"main"});
      if(next<before)throw std::runtime_error("STALE_EPOCH");
      Statement s(db_,"INSERT INTO durable_fences VALUES(?,?,?) ON CONFLICT(tenant,actor) DO UPDATE SET epoch=excluded.epoch");
      s.text(1,tenant);s.text(2,actor);s.integer(3,next);s.step();sql("COMMIT");
    }catch(...){rollback();throw;}
  }
  // Supervisor only. A read is a hint; begin/retire recheck authority inside
  // a write transaction. Lost begin receipts require reconciliation, not an
  // unconditional reissue. Caller must own placement authority.
  ActivationGeneration inspect_activation(const Identity& id,std::uint64_t current){
    verify_id(id,"inspect");
    std::lock_guard<std::mutex> held(mutex_);sql("BEGIN");
    try{auto g=generation_at(id,current);sql("COMMIT");return g;}
    catch(...){rollback();throw;}
  }
  ActivationGeneration begin_activation(const Identity& id,std::uint64_t current,std::uint64_t expected_generation){
    verify_id(id,"activate");
    if(expected_generation>INT64_MAX)throw std::invalid_argument("INVALID_GENERATION");
    std::lock_guard<std::mutex> held(mutex_);sql("BEGIN IMMEDIATE");
    try{
      const auto prior=generation_at(id,current);
      if(prior.active||prior.generation!=expected_generation)throw std::runtime_error("ACTIVATION_CONFLICT");
      if(prior.generation==INT64_MAX)throw std::runtime_error("ACTIVATION_GENERATION_EXHAUSTED");
      const auto next=prior.generation+1;
      Statement s(db_,"INSERT INTO durable_activation_generations_v1 VALUES(?,?,?,?,1) ON CONFLICT(tenant,actor) DO UPDATE SET epoch=excluded.epoch,generation=excluded.generation,active=1");
      s.text(1,id.tenant);s.text(2,id.actor);s.integer(3,current);s.integer(4,next);s.step();
      sql("COMMIT");return {current,next,true};
    }catch(...){rollback();throw;}
  }
  void retire_activation(const Identity& id,std::uint64_t current,std::uint64_t generation){
    verify_id(id,"retire");
    std::lock_guard<std::mutex> held(mutex_);sql("BEGIN IMMEDIATE");
    try{
      const auto g=generation_at(id,current);
      if(generation==0||g.generation!=generation||g.epoch!=current)
        throw std::runtime_error("STALE_ACTIVATION_GENERATION");
      if(g.active){
        Statement s(db_,"UPDATE durable_activation_generations_v1 SET active=0 WHERE tenant=? AND actor=? AND epoch=? AND generation=? AND active=1");
        s.text(1,id.tenant);s.text(2,id.actor);s.integer(3,current);s.integer(4,generation);s.step();
        if(sqlite3_changes(db_)!=1)throw std::runtime_error("ACTIVATION_CONFLICT");
      }
      sql("COMMIT");
    }catch(...){rollback();throw;}
  }
  std::optional<Receipt> resolve(const Identity& id,std::uint64_t current_epoch,
                                 const std::string& op,const std::vector<std::uint8_t>& request,std::uint64_t generation=0){
    verify_id(id,op);
    if(current_epoch==0||current_epoch>INT64_MAX||request.size()>65536)
      throw std::invalid_argument("INVALID_COMMAND_LOOKUP");
    std::lock_guard<std::mutex> held(mutex_);sql("BEGIN");
    try {
      authority_fence(id,current_epoch,generation);
      auto result=lookup(id,current_epoch,op,request);sql("COMMIT");return result;
    }catch(...){rollback();throw;}
  }
 private:
  Receipt append_new_command(const Identity& id,std::uint64_t current_epoch,const std::string& op,std::uint64_t expected,
                             const std::vector<std::uint8_t>& request,const std::vector<Event>& events,const std::vector<std::uint8_t>& reply,
                             std::uint64_t generation,const std::vector<OutboxEffect>& effects,const std::vector<std::uint8_t>& batch){
    if(version(id)!=expected)throw std::runtime_error("VERSION_CONFLICT");
    require_retained_quota_v1(db_,RetainedKindV1::Command,id.tenant,id.actor,1);
    require_retained_quota_v1(db_,RetainedKindV1::Event,id.tenant,id.actor,events.size());
    const auto first=expected+1,last=expected+events.size();
    Statement head(db_,"INSERT INTO durable_head VALUES(?,?,?,?) ON CONFLICT(tenant,actor,slot) DO UPDATE SET version=excluded.version");
    bind_identity(head,id);head.integer(4,last);head.step();
    Statement add(db_,"INSERT INTO durable_events VALUES(?,?,?,?,?,?)");
    for(std::size_t i=0;i<events.size();++i){
      check(sqlite3_reset(add.value));check(sqlite3_clear_bindings(add.value));
      bind_identity(add,id);add.integer(4,first+i);add.integer(5,events[i].schema);
      add.blob(6,events[i].bytes);add.step();
    }
    Statement inbox(db_,"INSERT INTO durable_command_inbox VALUES(?,?,?,?,?,?,?,?,?,?,?)");
    bind_identity(inbox,id);inbox.text(4,op);inbox.integer(5,current_epoch);
    inbox.integer(6,expected);inbox.blob(7,request);inbox.integer(8,first);
    inbox.integer(9,last);inbox.blob(10,batch);inbox.blob(11,reply);inbox.step();
    append_outbox(id,first,effects,generation);
    require_retained_bytes_v1(db_,RetainedBytesV1::Command,id.tenant,id.actor);
    require_retained_bytes_v1(db_,RetainedBytesV1::Event,id.tenant,id.actor);
    if(!effects.empty())require_retained_bytes_v1(db_,RetainedBytesV1::Outbox,id.tenant,id.actor);
    return {first,last,reply,false};
  }
 public:
  Receipt commit_command(const Identity& id,std::uint64_t current_epoch,
                         const std::string& op,std::uint64_t expected,
                         const std::vector<std::uint8_t>& request,
                         const std::vector<Event>& events,const std::vector<std::uint8_t>& reply,std::uint64_t generation=0,
                         const std::vector<OutboxEffect>& effects={}){
    verify_id(id,op);
    if(current_epoch==0||current_epoch>INT64_MAX||expected>INT64_MAX||
       request.size()>65536||reply.size()>65536)
      throw std::invalid_argument("INVALID_COMMAND_LIMITS");
    const auto batch=encode(events);
    if(expected>static_cast<std::uint64_t>(INT64_MAX)-events.size())
      throw std::invalid_argument("VERSION_EXHAUSTED");
    std::lock_guard<std::mutex> held(mutex_);sql("BEGIN IMMEDIATE");
    try {
      authority_fence(id,current_epoch,generation);
      auto prior=lookup(id,current_epoch,op,request);
      if(prior){sql("COMMIT");return *prior;}
      auto result=append_new_command(id,current_epoch,op,expected,request,events,reply,generation,effects,batch);
      sql("COMMIT");return result;
    }catch(...){rollback();throw;}
  }
  // Trusted host only. The queued timer row IS its durable inbox item.
  // Limits include retained terminal records; never silently expire an ID.
  enum class TimerStatus { Scheduled=0, Queued=1, Consumed=2, Cancelled=3, Full, NotDue, TooLate, Missing };
  struct TimerInfo { std::string id; std::uint64_t due; std::vector<std::uint8_t> payload; TimerStatus status; };
 private:
  static void bind_timer(Statement& s,const Identity& id,const std::string& timer){
    bind_identity(s,id);s.text(4,timer);
  }
  std::uint64_t timer_receipt_reserve(const Identity& id,const std::string& timer){
    Statement s(db_,"SELECT receipt_bytes FROM durable_timer_receipt_reservations_v1 WHERE tenant=? AND actor=? AND slot=? AND timer=?");
    bind_timer(s,id,timer);
    if(s.step()==SQLITE_DONE)return 0;
    if(sqlite3_column_type(s.value,0)!=SQLITE_INTEGER)throw std::runtime_error("CORRUPT_TIMER_RESERVATION");
    const auto n=sqlite3_column_int64(s.value,0);
    if(n<12||n>1114112)throw std::runtime_error("CORRUPT_TIMER_RESERVATION");
    return static_cast<std::uint64_t>(n);
  }
  static TimerStatus timer_phase(sqlite3_stmt* s,int col){
    if(sqlite3_column_type(s,col)!=SQLITE_INTEGER)throw std::runtime_error("CORRUPT_TIMER");
    const auto v=sqlite3_column_int64(s,col);
    if(v<0||v>3)throw std::runtime_error("CORRUPT_TIMER");
    return static_cast<TimerStatus>(v);
  }
  std::optional<TimerInfo> read_timer(const Identity& id,const std::string& timer){
    Statement s(db_,"SELECT due,payload,phase,first_version,last_version,event_batch,reply FROM durable_timers_v1 WHERE tenant=? AND actor=? AND slot=? AND timer=?");
    bind_timer(s,id,timer);
    if(s.step()==SQLITE_DONE)return std::nullopt;
    if(sqlite3_column_type(s.value,0)!=SQLITE_INTEGER||sqlite3_column_type(s.value,1)!=SQLITE_BLOB)
      throw std::runtime_error("CORRUPT_TIMER");
    const auto d=sqlite3_column_int64(s.value,0);
    if(d<0)
      throw std::runtime_error("CORRUPT_TIMER");
    const auto phase=timer_phase(s.value,2);
    const bool consumed=phase==TimerStatus::Consumed;
    if(consumed){
      if(sqlite3_column_type(s.value,3)!=SQLITE_INTEGER||sqlite3_column_type(s.value,4)!=SQLITE_INTEGER||
         sqlite3_column_type(s.value,5)!=SQLITE_BLOB||sqlite3_column_type(s.value,6)!=SQLITE_BLOB)
        throw std::runtime_error("CORRUPT_TIMER_RECEIPT");
      const auto first=sqlite3_column_int64(s.value,3),last=sqlite3_column_int64(s.value,4);
      if(first<1||last<first||last-first>=256||static_cast<std::uint64_t>(last)>version(id)||
         sqlite3_column_bytes(s.value,5)>1048576||sqlite3_column_bytes(s.value,6)>65536)
        throw std::runtime_error("CORRUPT_TIMER_RECEIPT");
    }else for(int col=3;col<=6;++col){
      if(sqlite3_column_type(s.value,col)!=SQLITE_NULL)throw std::runtime_error("CORRUPT_TIMER_RECEIPT");
    }
    return TimerInfo{timer,static_cast<std::uint64_t>(d),owned(s.value,1,65536),phase};
  }
  std::uint64_t timer_count(const Identity& id,bool queued){
    Statement s(db_,queued?"SELECT count(*) FROM durable_timers_v1 WHERE tenant=? AND actor=? AND slot=? AND phase=1":
      "SELECT count(*) FROM durable_timers_v1 WHERE tenant=? AND actor=? AND slot=?");
    bind_identity(s,id);
    if(s.step()!=SQLITE_ROW)throw std::runtime_error("CORRUPT_TIMER_COUNT");
    const auto n=sqlite3_column_int64(s.value,0);
    if(n<0||n>256||(queued&&n>16))throw std::runtime_error("CORRUPT_TIMER_COUNT");
    return static_cast<std::uint64_t>(n);
  }
  void move_timer(const Identity& id,const std::string& timer,TimerStatus before,TimerStatus after){
    Statement s(db_,"UPDATE durable_timers_v1 SET phase=? WHERE tenant=? AND actor=? AND slot=? AND timer=? AND phase=?");
    s.integer(1,static_cast<unsigned>(after));s.text(2,id.tenant);s.text(3,id.actor);s.text(4,id.slot);s.text(5,timer);
    s.integer(6,static_cast<unsigned>(before));s.step();
    if(sqlite3_changes(db_)!=1)throw std::runtime_error("TIMER_PHASE_CONFLICT");
  }
 public:
  TimerStatus schedule_timer(const Identity& id,std::uint64_t current,const std::string& timer,
                             std::uint64_t due,const std::vector<std::uint8_t>& payload,std::uint64_t generation=0,
                             std::uint64_t receipt_reserve=0){
    verify_id(id,timer);
    if(due>INT64_MAX||payload.size()>65536||(receipt_reserve&&(receipt_reserve<12||receipt_reserve>1114112)))throw std::invalid_argument("INVALID_TIMER_LIMITS");
    std::lock_guard<std::mutex> held(mutex_);sql("BEGIN IMMEDIATE");
    try{
      authority_fence(id,current,generation);
      auto prior=read_timer(id,timer);
      if(prior){
        if(prior->due!=due||prior->payload!=payload||timer_receipt_reserve(id,timer)!=receipt_reserve)throw std::runtime_error("TIMER_ID_CONFLICT");
        sql("COMMIT");return prior->status;
      }
      if(timer_receipt_reserve(id,timer)!=0)throw std::runtime_error("ORPHAN_TIMER_RESERVATION");
      if(timer_count(id,false)==256){sql("COMMIT");return TimerStatus::Full;}
      const auto limits=retained_limit_v1(RetainedKindV1::Timer);
      if(!retained_scope_fits_v1(db_,RetainedKindV1::Timer,id.tenant,&id.actor,limits.actor,1)||
         !retained_scope_fits_v1(db_,RetainedKindV1::Timer,id.tenant,nullptr,limits.tenant,1)){
        sql("COMMIT");return TimerStatus::Full;
      }
      Statement s(db_,"INSERT INTO durable_timers_v1(tenant,actor,slot,timer,due,payload,phase) VALUES(?,?,?,?,?,?,0)");
      bind_timer(s,id,timer);s.integer(5,due);s.blob(6,payload);s.step();
      if(receipt_reserve){
        Statement reserve(db_,"INSERT INTO durable_timer_receipt_reservations_v1 VALUES(?,?,?,?,?)");
        bind_timer(reserve,id,timer);reserve.integer(5,receipt_reserve);reserve.step();
      }
      if(!retained_bytes_scope_fits_v1(db_,RetainedBytesV1::Timer,id.tenant,&id.actor)||
         !retained_bytes_scope_fits_v1(db_,RetainedBytesV1::Timer,id.tenant,nullptr)){rollback();return TimerStatus::Full;}
      sql("COMMIT");return TimerStatus::Scheduled;
    }catch(...){rollback();throw;}
  }
  TimerStatus enqueue_timer(const Identity& id,std::uint64_t current,const std::string& timer,std::uint64_t trusted_now,std::uint64_t generation=0){
    verify_id(id,timer);
    if(trusted_now>INT64_MAX)throw std::invalid_argument("INVALID_TIMER_TIME");
    std::lock_guard<std::mutex> held(mutex_);sql("BEGIN IMMEDIATE");
    try{
      authority_fence(id,current,generation);auto prior=read_timer(id,timer);
      auto result=prior?prior->status:TimerStatus::Missing;
      if(result==TimerStatus::Scheduled){
        if(trusted_now<prior->due)result=TimerStatus::NotDue;
        else if(timer_count(id,true)==16)result=TimerStatus::Full;
        else{move_timer(id,timer,TimerStatus::Scheduled,TimerStatus::Queued);result=TimerStatus::Queued;}
      }
      sql("COMMIT");return result;
    }catch(...){rollback();throw;}
  }
  TimerStatus cancel_timer(const Identity& id,std::uint64_t current,const std::string& timer,std::uint64_t generation=0){
    verify_id(id,timer);std::lock_guard<std::mutex> held(mutex_);sql("BEGIN IMMEDIATE");
    try{
      authority_fence(id,current,generation);auto prior=read_timer(id,timer);
      auto result=prior?prior->status:TimerStatus::Missing;
      if(result==TimerStatus::Scheduled){move_timer(id,timer,TimerStatus::Scheduled,TimerStatus::Cancelled);result=TimerStatus::Cancelled;}
      else if(result==TimerStatus::Queued||result==TimerStatus::Consumed)result=TimerStatus::TooLate;
      sql("COMMIT");return result;
    }catch(...){rollback();throw;}
  }
  std::vector<TimerInfo> list_timers(const Identity& id,std::uint64_t current,std::uint64_t generation=0){
    verify_id(id,"list");std::lock_guard<std::mutex> held(mutex_);sql("BEGIN");
    try{
      authority_fence(id,current,generation);
      std::vector<TimerInfo> result;
      {
        Statement s(db_,"SELECT timer,due,payload,phase FROM durable_timers_v1 WHERE tenant=? AND actor=? AND slot=? ORDER BY due,timer LIMIT 257");
        bind_identity(s,id);
        while(s.step()==SQLITE_ROW){
          if(result.size()==256||sqlite3_column_type(s.value,0)!=SQLITE_TEXT||sqlite3_column_bytes(s.value,0)>128||
             sqlite3_column_type(s.value,1)!=SQLITE_INTEGER||sqlite3_column_int64(s.value,1)<0||sqlite3_column_type(s.value,2)!=SQLITE_BLOB)
            throw std::runtime_error("CORRUPT_TIMER");
          const auto* name=reinterpret_cast<const char*>(sqlite3_column_text(s.value,0));
          if(!name)throw std::runtime_error("CORRUPT_TIMER");
          std::string key(name,static_cast<std::size_t>(sqlite3_column_bytes(s.value,0)));
          if(!id_ok(key))throw std::runtime_error("CORRUPT_TIMER");
          auto prior=read_timer(id,key);
          if(!prior||prior->due!=static_cast<std::uint64_t>(sqlite3_column_int64(s.value,1))||prior->status!=timer_phase(s.value,3))
            throw std::runtime_error("CORRUPT_TIMER");
          result.push_back(std::move(*prior));
        }
      }
      sql("COMMIT");return result;
    }catch(...){rollback();throw;}
  }
 private:
  Receipt lookup_consumed_timer(const Identity& id,const std::string& timer){
    Receipt saved{};
    {
      Statement s(db_,"SELECT first_version,last_version,event_batch,reply FROM durable_timers_v1 WHERE tenant=? AND actor=? AND slot=? AND timer=?");
      bind_timer(s,id,timer);
      if(s.step()!=SQLITE_ROW)throw std::runtime_error("CORRUPT_TIMER_RECEIPT");
      if(sqlite3_column_type(s.value,0)!=SQLITE_INTEGER||sqlite3_column_type(s.value,1)!=SQLITE_INTEGER||
         sqlite3_column_type(s.value,2)!=SQLITE_BLOB||sqlite3_column_type(s.value,3)!=SQLITE_BLOB)
        throw std::runtime_error("CORRUPT_TIMER_RECEIPT");
      auto first=sqlite3_column_int64(s.value,0),last=sqlite3_column_int64(s.value,1);
      if(first<1||last<first||last-first>=256||static_cast<std::uint64_t>(last)>version(id))
        throw std::runtime_error("CORRUPT_TIMER_RECEIPT");
      const auto batch=decode(owned(s.value,2,1048576));
      if(batch.size()!=static_cast<std::size_t>(last-first+1))throw std::runtime_error("CORRUPT_TIMER_RECEIPT");
      Statement journal(db_,"SELECT version,schema,payload FROM durable_events WHERE tenant=? AND actor=? AND slot=? AND version>=? AND version<=? ORDER BY version");
      bind_identity(journal,id);journal.integer(4,static_cast<std::uint64_t>(first));journal.integer(5,static_cast<std::uint64_t>(last));
      for(std::size_t i=0;i<batch.size();++i){
        if(journal.step()!=SQLITE_ROW||sqlite3_column_type(journal.value,0)!=SQLITE_INTEGER||sqlite3_column_type(journal.value,1)!=SQLITE_INTEGER||
           sqlite3_column_int64(journal.value,0)!=first+static_cast<sqlite3_int64>(i)||
           sqlite3_column_int64(journal.value,1)!=batch[i].schema||owned(journal.value,2,65536)!=batch[i].bytes)
          throw std::runtime_error("INCOMPLETE_TIMER_JOURNAL");
      }
      if(journal.step()!=SQLITE_DONE)throw std::runtime_error("INCOMPLETE_TIMER_JOURNAL");
      saved={static_cast<std::uint64_t>(first),static_cast<std::uint64_t>(last),owned(s.value,3,65536),true};
    }
    return saved;
  }
 public:
  // Reconcile a timer acknowledgement without ever executing a pending turn.
  std::optional<Receipt> resolve_timer_receipt(const Identity& id,std::uint64_t current,const std::string& timer,std::uint64_t generation=0){
    verify_id(id,timer);
    std::lock_guard<std::mutex> held(mutex_);sql("BEGIN");
    try{
      authority_fence(id,current,generation);
      auto prior=read_timer(id,timer);
      std::optional<Receipt> result;
      if(prior&&prior->status==TimerStatus::Consumed)result=lookup_consumed_timer(id,timer);
      sql("COMMIT");return result;
    }catch(...){rollback();throw;}
  }
  Receipt consume_timer(const Identity& id,std::uint64_t current,const std::string& timer,
                        std::uint64_t expected,const std::vector<Event>& events,const std::vector<std::uint8_t>& reply,std::uint64_t generation=0,
                        const std::vector<OutboxEffect>& effects={}){
    verify_id(id,timer);
    if(expected>INT64_MAX||reply.size()>65536)throw std::invalid_argument("INVALID_TIMER_LIMITS");
    std::lock_guard<std::mutex> held(mutex_);sql("BEGIN IMMEDIATE");
    try{
      authority_fence(id,current,generation);auto prior=read_timer(id,timer);
      if(!prior)throw std::runtime_error("TIMER_MISSING");
      if(prior->status==TimerStatus::Consumed){
        auto saved=lookup_consumed_timer(id,timer);
        sql("COMMIT");return saved;
      }
      if(prior->status!=TimerStatus::Queued)throw std::runtime_error("TIMER_NOT_QUEUED");
      const auto batch=encode(events);
      const auto reserved=timer_receipt_reserve(id,timer);
      if(reserved&&batch.size()+reply.size()>reserved)throw std::runtime_error("TIMER_RECEIPT_RESERVATION_EXCEEDED");
      if(expected>static_cast<std::uint64_t>(INT64_MAX)-events.size())throw std::invalid_argument("VERSION_EXHAUSTED");
      if(version(id)!=expected)throw std::runtime_error("VERSION_CONFLICT");
      require_retained_quota_v1(db_,RetainedKindV1::Event,id.tenant,id.actor,events.size());
      const auto first=expected+1,last=expected+events.size();
      Statement head(db_,"INSERT INTO durable_head VALUES(?,?,?,?) ON CONFLICT(tenant,actor,slot) DO UPDATE SET version=excluded.version");
      bind_identity(head,id);head.integer(4,last);head.step();
      Statement add(db_,"INSERT INTO durable_events VALUES(?,?,?,?,?,?)");
      for(std::size_t i=0;i<events.size();++i){
        check(sqlite3_reset(add.value));check(sqlite3_clear_bindings(add.value));
        bind_identity(add,id);add.integer(4,first+i);add.integer(5,events[i].schema);add.blob(6,events[i].bytes);add.step();
      }
      Statement finish(db_,"UPDATE durable_timers_v1 SET phase=2,first_version=?,last_version=?,event_batch=?,reply=? WHERE tenant=? AND actor=? AND slot=? AND timer=? AND phase=1");
      finish.integer(1,first);finish.integer(2,last);finish.blob(3,batch);finish.blob(4,reply);
      finish.text(5,id.tenant);finish.text(6,id.actor);finish.text(7,id.slot);finish.text(8,timer);finish.step();
      if(sqlite3_changes(db_)!=1)throw std::runtime_error("TIMER_PHASE_CONFLICT");
      append_outbox(id,first,effects,generation);
      require_retained_bytes_v1(db_,RetainedBytesV1::Timer,id.tenant,id.actor);
      require_retained_bytes_v1(db_,RetainedBytesV1::Event,id.tenant,id.actor);
      if(!effects.empty())require_retained_bytes_v1(db_,RetainedBytesV1::Outbox,id.tenant,id.actor);
      sql("COMMIT");return {first,last,reply,false};
    }catch(...){rollback();throw;}
  }

  // Discovery is a trusted-host hint, never a grant or an activation. Cursor
  // denotes the last scanned live row, even if that row was not yet due.
  struct TimerCursor { Identity identity; std::string timer; };
  struct TimerCandidate { TimerCursor cursor; std::uint64_t due; TimerStatus status; };
  struct TimerPage {
    std::vector<TimerCandidate> ready;
    std::optional<TimerCursor> next;
    std::optional<std::uint64_t> next_due;
    bool end=false;
  };
 private:
  static std::string timer_key_column(sqlite3_stmt* s,int col){
    if(sqlite3_column_type(s,col)!=SQLITE_TEXT||sqlite3_column_bytes(s,col)>128)
      throw std::runtime_error("CORRUPT_TIMER_KEY");
    const auto* p=reinterpret_cast<const char*>(sqlite3_column_text(s,col));
    if(!p)throw std::runtime_error("CORRUPT_TIMER_KEY");
    std::string key(p,static_cast<std::size_t>(sqlite3_column_bytes(s,col)));
    if(!id_ok(key))throw std::runtime_error("CORRUPT_TIMER_KEY");
    return key;
  }
  static std::uint64_t timer_due_column(sqlite3_stmt* s,int col){
    if(sqlite3_column_type(s,col)!=SQLITE_INTEGER||sqlite3_column_int64(s,col)<0)
      throw std::runtime_error("CORRUPT_TIMER_DUE");
    return static_cast<std::uint64_t>(sqlite3_column_int64(s,col));
  }
 public:
  // Page work is bounded by live records, not by number of due matches.
  // An end page resets the cursor; inserts behind it are seen next sweep.
  TimerPage scan_live_timers(std::uint64_t trusted_now,
                             const std::optional<TimerCursor>& after,
                             unsigned limit){
    if(trusted_now>INT64_MAX||limit==0||limit>256)
      throw std::invalid_argument("INVALID_TIMER_SCAN_LIMIT");
    if(after)verify_id(after->identity,after->timer);
    std::lock_guard<std::mutex> held(mutex_);sql("BEGIN");
    try{
      TimerPage page;
      {
        Statement s(db_,after?
          "SELECT tenant,actor,slot,timer,due,phase FROM durable_timers_v1 INDEXED BY durable_timers_live_v1 WHERE phase IN (0,1) AND (tenant,actor,slot,timer)>(?,?,?,?) ORDER BY tenant,actor,slot,timer LIMIT ?":
          "SELECT tenant,actor,slot,timer,due,phase FROM durable_timers_v1 INDEXED BY durable_timers_live_v1 WHERE phase IN (0,1) ORDER BY tenant,actor,slot,timer LIMIT ?");
        if(after){bind_timer(s,after->identity,after->timer);s.integer(5,limit);}
        else s.integer(1,limit);
        unsigned visited=0;
        while(s.step()==SQLITE_ROW){
          TimerCursor key{{timer_key_column(s.value,0),timer_key_column(s.value,1),timer_key_column(s.value,2)},timer_key_column(s.value,3)};
          const auto due=timer_due_column(s.value,4);
          const auto phase=timer_phase(s.value,5);
          if(phase!=TimerStatus::Scheduled&&phase!=TimerStatus::Queued)
            throw std::runtime_error("CORRUPT_TIMER_PHASE");
          page.next=key;++visited;
          if(phase==TimerStatus::Queued||due<=trusted_now)page.ready.push_back({key,due,phase});
          else if(!page.next_due||due<*page.next_due)page.next_due=due;
        }
        page.end=visited<limit;
        if(page.end)page.next.reset();
      }
      sql("COMMIT");return page;
    }catch(...){rollback();throw;}
  }
  struct TimerBatch {
    std::vector<TimerInfo> queued;
    std::optional<std::uint64_t> next_due;
    unsigned newly_queued=0;
  };
  // Recheck authority and due eligibility in the write transaction. Return
  // existing queued work too, so a lost wake notification cannot lose work.
  // Caller must coalesce notifications and run only on the actor's serial
  // scheduler. No scheduler callback is executed inside the SQLite lock.
  TimerBatch pump_due_timers(const Identity& id,std::uint64_t current,
                             std::uint64_t trusted_now,std::uint64_t generation=0){
    verify_id(id,"pump");
    if(trusted_now>INT64_MAX)throw std::invalid_argument("INVALID_TIMER_TIME");
    std::lock_guard<std::mutex> held(mutex_);sql("BEGIN IMMEDIATE");
    try{
      authority_fence(id,current,generation);
      (void)timer_count(id,false);
      const auto free=16-timer_count(id,true);
      TimerBatch batch;
      std::vector<std::string> selected;
      {
        Statement s(db_,"SELECT timer FROM durable_timers_v1 WHERE tenant=? AND actor=? AND slot=? AND phase=0 AND due<=? ORDER BY due,timer LIMIT ?");
        bind_identity(s,id);s.integer(4,trusted_now);s.integer(5,free);
        while(s.step()==SQLITE_ROW)selected.push_back(timer_key_column(s.value,0));
      }
      for(const auto& key:selected){
        const auto prior=read_timer(id,key);
        if(!prior||prior->status!=TimerStatus::Scheduled||prior->due>trusted_now)throw std::runtime_error("CORRUPT_TIMER_QUEUE");
        move_timer(id,key,TimerStatus::Scheduled,TimerStatus::Queued);
      }
      batch.newly_queued=static_cast<unsigned>(selected.size());
      {
        Statement s(db_,"SELECT timer,due,payload,phase FROM durable_timers_v1 WHERE tenant=? AND actor=? AND slot=? AND phase=1 ORDER BY due,timer LIMIT 17");
        bind_identity(s,id);
        while(s.step()==SQLITE_ROW){
          if(batch.queued.size()==16||sqlite3_column_type(s.value,2)!=SQLITE_BLOB)
            throw std::runtime_error("CORRUPT_TIMER_QUEUE");
          const auto phase=timer_phase(s.value,3);
          if(phase!=TimerStatus::Queued)throw std::runtime_error("CORRUPT_TIMER_QUEUE");
          const auto prior=read_timer(id,timer_key_column(s.value,0));
          if(!prior||prior->status!=phase||prior->due!=timer_due_column(s.value,1))throw std::runtime_error("CORRUPT_TIMER_QUEUE");
          batch.queued.push_back(std::move(*prior));
        }
      }
      {
        Statement s(db_,"SELECT due FROM durable_timers_v1 WHERE tenant=? AND actor=? AND slot=? AND phase=0 ORDER BY due,timer LIMIT 1");
        bind_identity(s,id);
        if(s.step()==SQLITE_ROW)batch.next_due=timer_due_column(s.value,0);
      }
      sql("COMMIT");return batch;
    }catch(...){rollback();throw;}
  }

  // Trusted worker only. Stable delivery identity is (tenant, actor, slot,
  // first_version, ordinal). Reading never acknowledges or claims delivery.
  // A current-generation dispatcher must authenticate the destination's
  // receipt and enforce receiver-side idempotency before ack_outbox.
  std::vector<OutboxItem> pending_outbox(const Identity& id,std::uint64_t current,std::uint64_t generation,unsigned limit){
    verify_id(id,"outbox");
    if(generation==0||limit==0||limit>16)throw std::invalid_argument("INVALID_OUTBOX_LIMIT");
    std::lock_guard<std::mutex> held(mutex_);sql("BEGIN");
    try{
      authority_fence(id,current,generation);
      std::vector<OutboxItem> result;
      const auto head=version(id);
      {
        Statement s(db_,"SELECT first_version,ordinal,destination,payload FROM durable_outbox_v1 WHERE tenant=? AND actor=? AND slot=? AND ack IS NULL ORDER BY first_version,ordinal LIMIT ?");
        bind_identity(s,id);s.integer(4,limit);
        while(s.step()==SQLITE_ROW){
          if(sqlite3_column_type(s.value,0)!=SQLITE_INTEGER||sqlite3_column_type(s.value,1)!=SQLITE_INTEGER)
            throw std::runtime_error("CORRUPT_OUTBOX");
          const auto first=sqlite3_column_int64(s.value,0),ord=sqlite3_column_int64(s.value,1);
          if(first<1||static_cast<std::uint64_t>(first)>head||ord<0||ord>15)throw std::runtime_error("CORRUPT_OUTBOX");
          result.push_back({{static_cast<std::uint64_t>(first),static_cast<unsigned>(ord)},{timer_key_column(s.value,2),owned(s.value,3,65536)}});
        }
      }
      sql("COMMIT");return result;
    }catch(...){rollback();throw;}
  }
  OutboxAck ack_outbox(const Identity& id,std::uint64_t current,std::uint64_t generation,
                       OutboxId delivery,const std::vector<std::uint8_t>& receipt){
    verify_id(id,"ack");
    if(generation==0||delivery.first_version==0||delivery.first_version>INT64_MAX||delivery.ordinal>15||
       receipt.empty()||receipt.size()>4096)throw std::invalid_argument("INVALID_OUTBOX_ACK");
    std::lock_guard<std::mutex> held(mutex_);sql("BEGIN IMMEDIATE");
    try{
      authority_fence(id,current,generation);
      if(delivery.first_version>version(id))throw std::runtime_error("OUTBOX_MISSING");
      {
        Statement s(db_,"SELECT ack FROM durable_outbox_v1 WHERE tenant=? AND actor=? AND slot=? AND first_version=? AND ordinal=?");
        bind_identity(s,id);s.integer(4,delivery.first_version);s.integer(5,delivery.ordinal);
        if(s.step()!=SQLITE_ROW)throw std::runtime_error("OUTBOX_MISSING");
        if(sqlite3_column_type(s.value,0)!=SQLITE_NULL){
          if(owned(s.value,0,4096)!=receipt)throw std::runtime_error("OUTBOX_ACK_CONFLICT");
          sql("COMMIT");return OutboxAck::Duplicate;
        }
      }
      Statement s(db_,"UPDATE durable_outbox_v1 SET ack=? WHERE tenant=? AND actor=? AND slot=? AND first_version=? AND ordinal=? AND ack IS NULL");
      s.blob(1,receipt);s.text(2,id.tenant);s.text(3,id.actor);s.text(4,id.slot);s.integer(5,delivery.first_version);s.integer(6,delivery.ordinal);s.step();
      if(sqlite3_changes(db_)!=1)throw std::runtime_error("OUTBOX_ACK_CONFLICT");
      sql("COMMIT");return OutboxAck::Recorded;
    }catch(...){rollback();throw;}
  }

 private:
  std::optional<JournalBaseV2> read_journal_base(const Identity& id,const std::string& timeline,std::uint64_t head){
    Statement b(db_,"SELECT timeline,version,anchor,digest FROM durable_journal_base_v2 WHERE tenant=? AND actor=? AND slot=?");
    bind_identity(b,id);
    if(b.step()==SQLITE_DONE){
      Statement orphan(db_,"SELECT 1 FROM durable_snapshots_v2 WHERE tenant=? AND actor=? AND slot=?");
      bind_identity(orphan,id);if(orphan.step()==SQLITE_ROW)throw std::runtime_error("ORPHAN_JOURNAL_SNAPSHOT");
      return std::nullopt;
    }
    if(timer_key_column(b.value,0)!=timeline||sqlite3_column_type(b.value,1)!=SQLITE_INTEGER)
      throw std::runtime_error("CORRUPT_JOURNAL_BASE");
    const auto v=sqlite3_column_int64(b.value,1);
    if(v<0||static_cast<std::uint64_t>(v)>head)throw std::runtime_error("CORRUPT_JOURNAL_BASE");
    auto a=owned(b.value,2,32),d=owned(b.value,3,32);
    if(a.size()!=32||d.size()!=32)throw std::runtime_error("CORRUPT_JOURNAL_BASE");
    JournalBaseV2 base{static_cast<std::uint64_t>(v),{}};
    std::copy(a.begin(),a.end(),base.anchor.begin());
    const auto digest=journal_base_digest_v2(id.tenant,id.actor,id.slot,timeline,base);
    if(!std::equal(d.begin(),d.end(),digest.begin())||(!base.version&&base.anchor!=journal_genesis_v2(id.tenant,id.actor,id.slot,timeline)))
      throw std::runtime_error("JOURNAL_BASE_INTEGRITY_FAILURE");
    Statement prefix(db_,"SELECT 1 FROM durable_events WHERE tenant=? AND actor=? AND slot=? AND version<=? LIMIT 1");
    bind_identity(prefix,id);prefix.integer(4,base.version);
    if(prefix.step()==SQLITE_ROW)throw std::runtime_error("JOURNAL_PREFIX_PRESENT");
    Statement legacy(db_,"SELECT 1 FROM durable_snapshots_v1 WHERE tenant=? AND actor=? AND slot=?");
    bind_identity(legacy,id);if(legacy.step()==SQLITE_ROW)throw std::runtime_error("MIXED_SNAPSHOT_FORMAT");
    return base;
  }
  std::optional<DurableSnapshotV1> read_verified_snapshot(const Identity& id,const std::string& timeline,std::uint64_t head){
    const auto base=read_journal_base(id,timeline,head);
    Statement s(db_,base?"SELECT timeline,version,schema,anchor,digest,state FROM durable_snapshots_v2 WHERE tenant=? AND actor=? AND slot=?":"SELECT timeline,version,schema,anchor,digest,state FROM durable_snapshots_v1 WHERE tenant=? AND actor=? AND slot=?");
    bind_identity(s,id);
    if(s.step()==SQLITE_DONE){if(base)throw std::runtime_error("MISSING_INCREMENTAL_SNAPSHOT");return std::nullopt;}
    if(timer_key_column(s.value,0)!=timeline)throw std::runtime_error("SNAPSHOT_TIMELINE_CONFLICT");
    if(sqlite3_column_type(s.value,1)!=SQLITE_INTEGER||sqlite3_column_type(s.value,2)!=SQLITE_INTEGER)throw std::runtime_error("CORRUPT_SNAPSHOT");
    const auto v=sqlite3_column_int64(s.value,1),schema=sqlite3_column_int64(s.value,2);
    if(v<1||static_cast<std::uint64_t>(v)>head||(!base&&static_cast<std::uint64_t>(v)>snapshot_max_events_v1)||(base&&static_cast<std::uint64_t>(v)<base->version)||
       schema<1||static_cast<std::uint64_t>(schema)>UINT32_MAX)throw std::runtime_error("CORRUPT_SNAPSHOT");
    const auto a=owned(s.value,3,32),d=owned(s.value,4,32);
    if(a.size()!=32||d.size()!=32)throw std::runtime_error("CORRUPT_SNAPSHOT");
    DurableSnapshotV1 result{timeline,static_cast<std::uint64_t>(v),static_cast<std::uint32_t>(schema),{},{},owned(s.value,5,snapshot_max_bytes_v1)};
    std::copy(a.begin(),a.end(),result.anchor.begin());std::copy(d.begin(),d.end(),result.digest.begin());
    if(s.step()!=SQLITE_DONE)throw std::runtime_error("CORRUPT_SNAPSHOT");
    const auto anchor=base?journal_extend_v2(db_,id.tenant,id.actor,id.slot,timeline,*base,result.version):journal_anchor_v1(db_,id.tenant,id.actor,id.slot,timeline,result.version);
    const auto digest=base?snapshot_digest_v2(id.tenant,id.actor,id.slot,timeline,result.version,result.schema,result.anchor,result.state):snapshot_digest_v1(id.tenant,id.actor,id.slot,timeline,result.version,result.schema,result.anchor,result.state);
    if(anchor!=result.anchor||digest!=result.digest)
      throw std::runtime_error("SNAPSHOT_INTEGRITY_FAILURE");
    return result;
  }
 public:
  // Snapshot version is a verified prefix, NOT a producer settlement horizon.
  // The trusted reducer is responsible for producing the correct state bytes.
  // No event or receipt is deleted. Caller supplies the durable timeline.
  std::optional<DurableSnapshotV1> load_snapshot(const Identity& id,std::uint64_t current,std::uint64_t generation,const std::string& timeline){
    verify_id(id,timeline);
    if(!generation)throw std::invalid_argument("INVALID_SNAPSHOT_AUTHORITY");
    std::lock_guard<std::mutex> held(mutex_);sql("BEGIN");
    try{
      authority_fence(id,current,generation);verify_slot_timeline(id,timeline);
      const auto head=version(id);
      auto result=read_verified_snapshot(id,timeline,head);
      sql("COMMIT");return result;
    }catch(...){rollback();throw;}
  }
  DurableSnapshotV1 save_snapshot(const Identity& id,std::uint64_t current,std::uint64_t generation,const std::string& timeline,
                                  std::uint64_t expected,std::uint32_t schema,const std::vector<std::uint8_t>& state){
    verify_id(id,timeline);
    if(!generation||!expected||expected>INT64_MAX||!schema||state.size()>snapshot_max_bytes_v1)
      throw std::invalid_argument("INVALID_SNAPSHOT");
    std::lock_guard<std::mutex> held(mutex_);sql("BEGIN IMMEDIATE");
    try{
      authority_fence(id,current,generation);verify_slot_timeline(id,timeline);
      const auto head=version(id);
      auto prior=read_verified_snapshot(id,timeline,head);
      if(prior&&prior->version==expected){
        if(prior->schema!=schema||prior->state!=state)throw std::runtime_error("SNAPSHOT_RETRY_CONFLICT");
        sql("COMMIT");return *prior;
      }
      if(head!=expected||(prior&&prior->version>expected))throw std::runtime_error("VERSION_CONFLICT");
      const auto base=read_journal_base(id,timeline,head);
      auto anchor=base?journal_extend_v2(db_,id.tenant,id.actor,id.slot,timeline,*base,expected):journal_anchor_v1(db_,id.tenant,id.actor,id.slot,timeline,expected);
      auto digest=base?snapshot_digest_v2(id.tenant,id.actor,id.slot,timeline,expected,schema,anchor,state):snapshot_digest_v1(id.tenant,id.actor,id.slot,timeline,expected,schema,anchor,state);
      Statement s(db_,base?"INSERT INTO durable_snapshots_v2 VALUES(?,?,?,?,?,?,?,?,?) ON CONFLICT(tenant,actor,slot) DO UPDATE SET version=excluded.version,schema=excluded.schema,anchor=excluded.anchor,digest=excluded.digest,state=excluded.state":"INSERT INTO durable_snapshots_v1 VALUES(?,?,?,?,?,?,?,?,?) ON CONFLICT(tenant,actor,slot) DO UPDATE SET version=excluded.version,schema=excluded.schema,anchor=excluded.anchor,digest=excluded.digest,state=excluded.state");
      bind_identity(s,id);s.text(4,timeline);s.integer(5,expected);s.integer(6,schema);
      s.blob(7,{anchor.begin(),anchor.end()});s.blob(8,{digest.begin(),digest.end()});s.blob(9,state);s.step();
      require_retained_bytes_v1(db_,RetainedBytesV1::Snapshot,id.tenant,id.actor);
      sql("COMMIT");return {timeline,expected,schema,anchor,digest,state};
    }catch(...){rollback();throw;}
  }

 private:
  static void verify_producer(const Identity& id,const std::string& timeline,const std::string& producer){
    verify_id(id,timeline);
    if(!id_ok(producer)||producer.size()>64)throw std::invalid_argument("INVALID_PRODUCER");
  }
  // '@' is forbidden in all public legacy command IDs. No aliasing with
  // arbitrary legacy IDs; timeline is pinned separately for the whole slot.
  static std::string producer_op(const std::string& producer,std::uint64_t sequence){
    return "@seq:"+producer+":"+std::to_string(sequence);
  }
  void verify_slot_timeline(const Identity& id,const std::string& timeline){
    Statement s(db_,"SELECT timeline FROM durable_producers_v1 WHERE tenant=? AND actor=? AND slot=? LIMIT 33");
    bind_identity(s,id);unsigned count=0;
    while(s.step()==SQLITE_ROW){
      if(++count>32||timer_key_column(s.value,0)!=timeline)throw std::runtime_error("PRODUCER_TIMELINE_CONFLICT");
    }
    Statement snap(db_,"SELECT timeline FROM durable_snapshots_v1 WHERE tenant=? AND actor=? AND slot=?");
    bind_identity(snap,id);
    if(snap.step()==SQLITE_ROW&&timer_key_column(snap.value,0)!=timeline)throw std::runtime_error("SNAPSHOT_TIMELINE_CONFLICT");
    Statement base(db_,"SELECT timeline FROM durable_journal_base_v2 WHERE tenant=? AND actor=? AND slot=?");
    bind_identity(base,id);if(base.step()==SQLITE_ROW&&timer_key_column(base.value,0)!=timeline)throw std::runtime_error("JOURNAL_TIMELINE_CONFLICT");
  }
  std::uint64_t compacted_through(const Identity& id,const std::string& producer){
    Statement s(db_,"SELECT through FROM durable_producer_compaction_v1 WHERE tenant=? AND actor=? AND slot=? AND producer=?");
    bind_identity(s,id);s.text(4,producer);
    if(s.step()==SQLITE_DONE)return 0;
    if(sqlite3_column_type(s.value,0)!=SQLITE_INTEGER||sqlite3_column_int64(s.value,0)<=0)
      throw std::runtime_error("CORRUPT_COMPACTION_CURSOR");
    return static_cast<std::uint64_t>(sqlite3_column_int64(s.value,0));
  }
  std::optional<ProducerProgressV1> read_producer(const Identity& id,const std::string& producer){
    Statement s(db_,"SELECT accepted,settled FROM durable_producers_v1 WHERE tenant=? AND actor=? AND slot=? AND producer=?");
    bind_identity(s,id);s.text(4,producer);
    if(s.step()==SQLITE_DONE){
      if(compacted_through(id,producer)!=0)throw std::runtime_error("ORPHAN_COMPACTION_CURSOR");
      return std::nullopt;
    }
    if(sqlite3_column_type(s.value,0)!=SQLITE_INTEGER||sqlite3_column_type(s.value,1)!=SQLITE_INTEGER)throw std::runtime_error("CORRUPT_PRODUCER");
    const auto a=sqlite3_column_int64(s.value,0),h=sqlite3_column_int64(s.value,1);
    if(h<0||a<h||compacted_through(id,producer)>static_cast<std::uint64_t>(h))throw std::runtime_error("CORRUPT_PRODUCER");
    return ProducerProgressV1{static_cast<std::uint64_t>(a),static_cast<std::uint64_t>(h)};
  }
  std::optional<unsigned> producer_manifest(const Identity& id,const std::string& producer,std::uint64_t sequence,const Receipt* receipt){
    Statement s(db_,"SELECT first_version,last_version,effects FROM durable_producer_turns_v1 WHERE tenant=? AND actor=? AND slot=? AND producer=? AND sequence=?");
    bind_identity(s,id);s.text(4,producer);s.integer(5,sequence);
    if(s.step()==SQLITE_DONE)return std::nullopt;
    for(int i=0;i<3;++i)if(sqlite3_column_type(s.value,i)!=SQLITE_INTEGER)throw std::runtime_error("CORRUPT_PRODUCER_MANIFEST");
    const auto first=sqlite3_column_int64(s.value,0),last=sqlite3_column_int64(s.value,1),effects=sqlite3_column_int64(s.value,2);
    if(first<1||last<first||effects<0||effects>16||
       (receipt&&(receipt->first_version!=static_cast<std::uint64_t>(first)||receipt->last_version!=static_cast<std::uint64_t>(last))))
      throw std::runtime_error("CORRUPT_PRODUCER_MANIFEST");
    return static_cast<unsigned>(effects);
  }
  ProducerDecisionV1 classify_producer(const Identity& id,std::uint64_t current,const std::string& producer,
      ProducerProgressV1 p,std::uint64_t sequence,const std::vector<std::uint8_t>& request){
    const auto status=producer_admission_v1(p,sequence);
    if(status==ProducerAdmissionV1::Expired||status==ProducerAdmissionV1::Gap)return {status,std::nullopt};
    if(status==ProducerAdmissionV1::Duplicate){
      auto prior=lookup(id,current,producer_op(producer,sequence),request);
      if(!prior||!producer_manifest(id,producer,sequence,&*prior))throw std::runtime_error("INCOMPLETE_PRODUCER_RECEIPT");
      return {ProducerAdmissionV1::Duplicate,std::move(prior)};
    }
    // A receipt ahead of accepted is inconsistent, not a new operation.
    if(producer_manifest(id,producer,sequence,nullptr)||lookup(id,current,producer_op(producer,sequence),request))throw std::runtime_error("CORRUPT_PRODUCER");
    return {ProducerAdmissionV1::Next,std::nullopt};
  }
 public:
  // Explicit trusted enrollment, not implicit registration by a message.
  ProducerProgressV1 register_producer(const Identity& id,std::uint64_t current,std::uint64_t generation,
      const std::string& timeline,const std::string& producer){
    verify_producer(id,timeline,producer);
    if(!generation)throw std::invalid_argument("INVALID_PRODUCER_AUTHORITY");
    std::lock_guard<std::mutex> held(mutex_);sql("BEGIN IMMEDIATE");
    try{
      authority_fence(id,current,generation);verify_slot_timeline(id,timeline);
      if(auto p=read_producer(id,producer)){sql("COMMIT");return *p;}
      require_retained_quota_v1(db_,RetainedKindV1::Producer,id.tenant,id.actor,1);
      Statement count(db_,"SELECT count(*) FROM (SELECT 1 FROM durable_producers_v1 WHERE tenant=? AND actor=? AND slot=? LIMIT 32)");
      bind_identity(count,id);
      if(count.step()!=SQLITE_ROW||sqlite3_column_int64(count.value,0)>=32)throw std::runtime_error("PRODUCER_SLOT_FULL");
      Statement s(db_,"INSERT INTO durable_producers_v1 VALUES(?,?,?,?,?,0,0)");
      bind_identity(s,id);s.text(4,producer);s.text(5,timeline);s.step();
      sql("COMMIT");return {};
    }catch(...){rollback();throw;}
  }
  // Pre-execution hint only. Runtime must serialize turns; commit rechecks.
  ProducerDecisionV1 inspect_producer_command(const Identity& id,std::uint64_t current,std::uint64_t generation,
      const std::string& timeline,const std::string& producer,std::uint64_t sequence,const std::vector<std::uint8_t>& request){
    verify_producer(id,timeline,producer);
    if(!generation||!sequence||sequence>INT64_MAX||request.size()>65536)throw std::invalid_argument("INVALID_PRODUCER_COMMAND");
    std::lock_guard<std::mutex> held(mutex_);sql("BEGIN");
    try{
      authority_fence(id,current,generation);verify_slot_timeline(id,timeline);
      auto p=read_producer(id,producer);if(!p)throw std::runtime_error("UNKNOWN_PRODUCER");
      auto decision=classify_producer(id,current,producer,*p,sequence,request);
      sql("COMMIT");return decision;
    }catch(...){rollback();throw;}
  }
  ProducerDecisionV1 commit_producer_command(const Identity& id,std::uint64_t current,std::uint64_t generation,
      const std::string& timeline,const std::string& producer,std::uint64_t sequence,std::uint64_t expected,
      const std::vector<std::uint8_t>& request,const std::vector<Event>& events,const std::vector<std::uint8_t>& reply,
      const std::vector<OutboxEffect>& effects={}){
    verify_producer(id,timeline,producer);
    if(!generation||!sequence||sequence>INT64_MAX||expected>INT64_MAX||request.size()>65536||reply.size()>65536)
      throw std::invalid_argument("INVALID_PRODUCER_COMMAND");
    std::lock_guard<std::mutex> held(mutex_);sql("BEGIN IMMEDIATE");
    try{
      authority_fence(id,current,generation);verify_slot_timeline(id,timeline);
      auto p=read_producer(id,producer);if(!p)throw std::runtime_error("UNKNOWN_PRODUCER");
      auto decision=classify_producer(id,current,producer,*p,sequence,request);
      if(decision.status!=ProducerAdmissionV1::Next){sql("COMMIT");return decision;}
      const auto batch=encode(events);
      if(expected>static_cast<std::uint64_t>(INT64_MAX)-events.size())throw std::invalid_argument("VERSION_EXHAUSTED");
      auto result=append_new_command(id,current,producer_op(producer,sequence),expected,request,events,reply,generation,effects,batch);
      {
        Statement manifest(db_,"INSERT INTO durable_producer_turns_v1 VALUES(?,?,?,?,?,?,?,?)");
        bind_identity(manifest,id);manifest.text(4,producer);manifest.integer(5,sequence);
        manifest.integer(6,result.first_version);manifest.integer(7,result.last_version);manifest.integer(8,effects.size());manifest.step();
      }
      Statement s(db_,"UPDATE durable_producers_v1 SET accepted=? WHERE tenant=? AND actor=? AND slot=? AND producer=? AND accepted=?");
      s.integer(1,sequence);s.text(2,id.tenant);s.text(3,id.actor);s.text(4,id.slot);s.text(5,producer);s.integer(6,p->accepted);s.step();
      if(sqlite3_changes(db_)!=1)throw std::runtime_error("PRODUCER_SEQUENCE_CONFLICT");
      sql("COMMIT");return {ProducerAdmissionV1::Committed,std::move(result)};
    }catch(...){rollback();throw;}
  }

 private:
  struct SettledTurnV1 { Receipt receipt; unsigned effects; };
  SettledTurnV1 validate_settled_turn(const Identity& id,std::uint64_t current,const std::string& producer,
                                      std::uint64_t seq,std::uint64_t snapshot_version){
    const auto op=producer_op(producer,seq);
    std::vector<std::uint8_t> request;
    {
      Statement row(db_,"SELECT request FROM durable_command_inbox WHERE tenant=? AND actor=? AND slot=? AND op=?");
      bind_identity(row,id);row.text(4,op);
      if(row.step()!=SQLITE_ROW)throw std::runtime_error("INCOMPLETE_PRODUCER_RECEIPT");
      request=owned(row.value,0,65536);
    }
    auto r=lookup(id,current,op,request);
    if(!r||r->last_version>snapshot_version)
      throw std::runtime_error("SETTLEMENT_SNAPSHOT_COVERAGE");
    const auto expected_effects=producer_manifest(id,producer,seq,&*r);
    if(!expected_effects)throw std::runtime_error("INCOMPLETE_PRODUCER_MANIFEST");
    Statement effects(db_,"SELECT first_version,ordinal,ack FROM durable_outbox_v1 WHERE tenant=? AND actor=? AND slot=? AND first_version>=? AND first_version<=? ORDER BY first_version,ordinal LIMIT 17");
    bind_identity(effects,id);effects.integer(4,r->first_version);effects.integer(5,r->last_version);
    unsigned ordinal=0;
    while(effects.step()==SQLITE_ROW){
      if(ordinal>=16||sqlite3_column_type(effects.value,0)!=SQLITE_INTEGER||
         sqlite3_column_type(effects.value,1)!=SQLITE_INTEGER||
         sqlite3_column_int64(effects.value,0)!=static_cast<sqlite3_int64>(r->first_version)||
         sqlite3_column_int64(effects.value,1)!=ordinal++)
        throw std::runtime_error("CORRUPT_OUTBOX");
      if(sqlite3_column_type(effects.value,2)==SQLITE_NULL||owned(effects.value,2,4096).empty())
        throw std::runtime_error("SETTLEMENT_PENDING_EFFECT");
    }
    if(ordinal!=*expected_effects)throw std::runtime_error("INCOMPLETE_PRODUCER_OUTBOX");
    return {*r,*expected_effects};
  }
 public:
  // Trusted settlement assertion from the authenticated producer. This only
  // advances the replay floor; does not delete receipts/events/effects.
  // At most 32 newly settled sequences per transaction.
  ProducerProgressV1 settle_producer(const Identity& id,std::uint64_t current,std::uint64_t generation,
      const std::string& timeline,const std::string& producer,std::uint64_t expected_floor,std::uint64_t through){
    verify_producer(id,timeline,producer);
    if(!generation||through>INT64_MAX||expected_floor>through)throw std::invalid_argument("INVALID_PRODUCER_SETTLEMENT");
    std::lock_guard<std::mutex> held(mutex_);sql("BEGIN IMMEDIATE");
    try{
      authority_fence(id,current,generation);verify_slot_timeline(id,timeline);
      auto p=read_producer(id,producer);if(!p)throw std::runtime_error("UNKNOWN_PRODUCER");
      if(through==p->settled){sql("COMMIT");return *p;}
      if(!producer_settlement_fits_v1(*p,expected_floor,through))
        throw std::runtime_error("PRODUCER_SETTLEMENT_CONFLICT");
      const auto snap=read_verified_snapshot(id,timeline,version(id));
      if(!snap)throw std::runtime_error("SETTLEMENT_REQUIRES_SNAPSHOT");
      std::uint64_t previous_last=0;
      // Validate receipts, contiguous journal and acknowledged effect inventory.
      for(auto seq=p->settled+1;;++seq){
        const auto turn=validate_settled_turn(id,current,producer,seq,snap->version);
        if(turn.receipt.first_version<=previous_last)throw std::runtime_error("SETTLEMENT_SNAPSHOT_COVERAGE");
        previous_last=turn.receipt.last_version;
        if(seq==through)break;
      }
      Statement s(db_,"UPDATE durable_producers_v1 SET settled=? WHERE tenant=? AND actor=? AND slot=? AND producer=? AND settled=? AND accepted=?");
      s.integer(1,through);s.text(2,id.tenant);s.text(3,id.actor);s.text(4,id.slot);s.text(5,producer);s.integer(6,p->settled);s.integer(7,p->accepted);s.step();
      if(sqlite3_changes(db_)!=1)throw std::runtime_error("PRODUCER_SETTLEMENT_CONFLICT");
      sql("COMMIT");return {p->accepted,through};
    }catch(...){rollback();throw;}
  }

 private:
  void verify_exclusive_turn(const Identity& id,const std::string& producer,std::uint64_t seq,const Receipt& r){
    // An outbox identity belongs to exactly one event interval. Do not delete
    // effects if another command, consumed timer or manifest claims that range.
    {
      Statement s(db_,"SELECT 1 FROM durable_command_inbox WHERE tenant=? AND actor=? AND slot=? AND op<>? AND first_version<=? AND last_version>=? LIMIT 1");
      bind_identity(s,id);s.text(4,producer_op(producer,seq));s.integer(5,r.last_version);s.integer(6,r.first_version);
      if(s.step()==SQLITE_ROW)throw std::runtime_error("COMPACTION_SHARED_COMMAND_RANGE");
    }
    {
      Statement s(db_,"SELECT 1 FROM durable_timers_v1 WHERE tenant=? AND actor=? AND slot=? AND phase=2 AND first_version<=? AND last_version>=? LIMIT 1");
      bind_identity(s,id);s.integer(4,r.last_version);s.integer(5,r.first_version);
      if(s.step()==SQLITE_ROW)throw std::runtime_error("COMPACTION_SHARED_TIMER_RANGE");
    }
    {
      Statement s(db_,"SELECT 1 FROM durable_producer_turns_v1 WHERE tenant=? AND actor=? AND slot=? AND NOT(producer=? AND sequence=?) AND first_version<=? AND last_version>=? LIMIT 1");
      bind_identity(s,id);s.text(4,producer);s.integer(5,seq);s.integer(6,r.last_version);s.integer(7,r.first_version);
      if(s.step()==SQLITE_ROW)throw std::runtime_error("COMPACTION_SHARED_MANIFEST_RANGE");
    }
  }
 public:
  // Reclaim only settled sequenced receipts and acknowledged outbound rows.
  // Journal, snapshots, arbitrary-ID commands, timers and replay floor remain.
  // No network send or callbacks; storage worker only.
  CompactionProgressV1 compact_producer_receipts(const Identity& id,std::uint64_t current,std::uint64_t generation,
      const std::string& timeline,const std::string& producer,std::uint64_t expected,std::uint64_t through){
    verify_producer(id,timeline,producer);
    if(!generation||through>INT64_MAX||expected>through)throw std::invalid_argument("INVALID_COMPACTION");
    std::lock_guard<std::mutex> held(mutex_);sql("BEGIN IMMEDIATE");
    try{
      authority_fence(id,current,generation);verify_slot_timeline(id,timeline);
      auto p=read_producer(id,producer);if(!p)throw std::runtime_error("UNKNOWN_PRODUCER");
      const auto before=compacted_through(id,producer);
      if(!compaction_fits_v1(p->accepted,p->settled,before,expected,through))throw std::runtime_error("COMPACTION_CURSOR_CONFLICT");
      if(through==before){sql("COMMIT");return {before,0,0};}
      const auto snap=read_verified_snapshot(id,timeline,version(id));
      if(!snap)throw std::runtime_error("COMPACTION_REQUIRES_SNAPSHOT");
      CompactionProgressV1 result{through,0,0};
      CompactionRowsV1 rows(db_,id.tenant,id.actor,id.slot);
      std::uint64_t last=0;
      for(auto seq=before+1;;++seq){
        const auto turn=validate_settled_turn(id,current,producer,seq,snap->version);
        const auto& r=turn.receipt;
        if(r.first_version<=last)throw std::runtime_error("COMPACTION_RANGE_ORDER");
        last=r.last_version;
        verify_exclusive_turn(id,producer,seq,r);
        rows.erase_turn(producer,seq,r.first_version,turn.effects);
        ++result.commands;result.effects+=turn.effects;
        if(seq==through)break;
      }
      rows.advance(producer,before,through);
      sql("COMMIT");return result;
    }catch(...){rollback();throw;}
  }

  // One-way explicit v1 -> v2 migration. Requires a verified current-head
  // snapshot; no data deletion except replacement of that snapshot format.
  DurableSnapshotV1 enable_incremental_journal(const Identity& id,std::uint64_t current,std::uint64_t generation,const std::string& timeline){
    verify_id(id,timeline);if(!generation)throw std::invalid_argument("INVALID_SNAPSHOT_AUTHORITY");
    std::lock_guard<std::mutex> held(mutex_);sql("BEGIN IMMEDIATE");
    try{
      authority_fence(id,current,generation);verify_slot_timeline(id,timeline);
      const auto head=version(id);auto snap=read_verified_snapshot(id,timeline,head);
      if(!snap)throw std::runtime_error("INCREMENTAL_REQUIRES_SNAPSHOT");
      if(read_journal_base(id,timeline,head)){sql("COMMIT");return *snap;}
      if(snap->version!=head)throw std::runtime_error("INCREMENTAL_REQUIRES_CURRENT_SNAPSHOT");
      JournalBaseV2 base{0,journal_genesis_v2(id.tenant,id.actor,id.slot,timeline)};
      const auto bd=journal_base_digest_v2(id.tenant,id.actor,id.slot,timeline,base);
      snap->anchor=journal_extend_v2(db_,id.tenant,id.actor,id.slot,timeline,base,head);
      snap->digest=snapshot_digest_v2(id.tenant,id.actor,id.slot,timeline,head,snap->schema,snap->anchor,snap->state);
      {
        Statement s(db_,"INSERT INTO durable_journal_base_v2 VALUES(?,?,?,?,?,?,?)");
        bind_identity(s,id);s.text(4,timeline);s.integer(5,0);s.blob(6,{base.anchor.begin(),base.anchor.end()});s.blob(7,{bd.begin(),bd.end()});s.step();
      }
      {
        Statement s(db_,"INSERT INTO durable_snapshots_v2 VALUES(?,?,?,?,?,?,?,?,?)");
        bind_identity(s,id);s.text(4,timeline);s.integer(5,head);s.integer(6,snap->schema);s.blob(7,{snap->anchor.begin(),snap->anchor.end()});s.blob(8,{snap->digest.begin(),snap->digest.end()});s.blob(9,snap->state);s.step();
      }
      {
        Statement s(db_,"DELETE FROM durable_snapshots_v1 WHERE tenant=? AND actor=? AND slot=?");
        bind_identity(s,id);s.step();if(sqlite3_changes(db_)!=1)throw std::runtime_error("SNAPSHOT_MIGRATION_CONFLICT");
      }
      sql("COMMIT");return *snap;
    }catch(...){rollback();throw;}
  }
  // Only a prefix unreferenced by all known retained receipts/effects may be
  // removed. A legacy command or consumed timer may pin the prefix forever.
  // The base and deletion commit together; never reset the logical head.
  JournalBaseV2 truncate_journal(const Identity& id,std::uint64_t current,std::uint64_t generation,const std::string& timeline,std::uint64_t expected,std::uint64_t through){
    verify_id(id,timeline);
    if(!generation||expected>through||through>INT64_MAX)throw std::invalid_argument("INVALID_JOURNAL_TRUNCATION");
    std::lock_guard<std::mutex> held(mutex_);sql("BEGIN IMMEDIATE");
    try{
      authority_fence(id,current,generation);verify_slot_timeline(id,timeline);
      const auto head=version(id);const auto base=read_journal_base(id,timeline,head);
      if(!base)throw std::runtime_error("INCREMENTAL_JOURNAL_REQUIRED");
      const auto snap=read_verified_snapshot(id,timeline,head);
      if(!snap||through>snap->version)throw std::runtime_error("TRUNCATION_SNAPSHOT_COVERAGE");
      if(through==base->version){sql("COMMIT");return *base;}
      if(expected!=base->version||through<expected||through-expected>256)throw std::runtime_error("JOURNAL_TRUNCATION_CONFLICT");
      // Reject malformed references as well as live references into the prefix.
      const char* guards[]={
        "SELECT 1 FROM durable_command_inbox WHERE tenant=? AND actor=? AND slot=? AND (typeof(first_version)<>'integer' OR typeof(last_version)<>'integer' OR first_version<=? OR last_version<first_version) LIMIT 1",
        "SELECT 1 FROM durable_timers_v1 WHERE tenant=? AND actor=? AND slot=? AND phase=2 AND (typeof(first_version)<>'integer' OR typeof(last_version)<>'integer' OR first_version<=? OR last_version<first_version) LIMIT 1",
        "SELECT 1 FROM durable_producer_turns_v1 WHERE tenant=? AND actor=? AND slot=? AND (first_version<=? OR last_version<first_version) LIMIT 1",
        "SELECT 1 FROM durable_outbox_v1 WHERE tenant=? AND actor=? AND slot=? AND first_version<=? LIMIT 1"};
      for(const auto* q:guards){Statement s(db_,q);bind_identity(s,id);s.integer(4,through);if(s.step()==SQLITE_ROW)throw std::runtime_error("JOURNAL_PREFIX_REFERENCED");}
      JournalBaseV2 next{through,journal_extend_v2(db_,id.tenant,id.actor,id.slot,timeline,*base,through)};
      journal_truncate_rows_v2(db_,id.tenant,id.actor,id.slot,timeline,expected,next);
      // Verify the surviving suffix still produces the exact saved snapshot.
      if(!read_verified_snapshot(id,timeline,head))throw std::runtime_error("MISSING_INCREMENTAL_SNAPSHOT");
      sql("COMMIT");return next;
    }catch(...){rollback();throw;}
  }

  // Worker-side read only: capture authority, head, verified snapshot and
  // structurally valid complete tail from ONE SQLite read transaction.
  // Does not invoke a reducer, publish guest state or activate a scheduler.
  // No snapshot means trusted initial state at version 0.
  DurableRecoveryBundleV1 load_recovery_bundle(const Identity& id,std::uint64_t current,
      std::uint64_t generation,const std::string& timeline){
    verify_id(id,timeline);
    if(!generation)throw std::invalid_argument("INVALID_RECOVERY_AUTHORITY");
    std::lock_guard<std::mutex> held(mutex_);sql("BEGIN");
    try{
      authority_fence(id,current,generation);verify_slot_timeline(id,timeline);
      const auto head=version(id);
      auto snap=read_verified_snapshot(id,timeline,head);
      auto tail=read_recovery_tail_v1(db_,id.tenant,id.actor,id.slot,snap?snap->version:0,head);
      sql("COMMIT");return {head,std::move(snap),std::move(tail)};
    }catch(...){rollback();throw;}
  }
  // Recheck after worker-side reducer replay. This is only a point-in-time
  // fence; supervisor must serialize state publication and turn admission
  // with placement/activation transitions. Not a transferable capability.
  bool recovery_head_current(const Identity& id,std::uint64_t current,
      std::uint64_t generation,const std::string& timeline,std::uint64_t observed_head){
    verify_id(id,timeline);
    if(!generation||observed_head>INT64_MAX)throw std::invalid_argument("INVALID_RECOVERY_AUTHORITY");
    std::lock_guard<std::mutex> held(mutex_);sql("BEGIN");
    try{
      authority_fence(id,current,generation);verify_slot_timeline(id,timeline);
      const bool same=version(id)==observed_head;
      sql("COMMIT");return same;
    }catch(...){rollback();throw;}
  }

};
} // namespace oresforge::runtime::durable
