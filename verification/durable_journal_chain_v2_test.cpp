#include "runtime/durable_journal_chain_v2.hpp"
#include <iostream>
#include <string>
using namespace oresforge::runtime::durable;
static unsigned checks=0;
static void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);++checks;}
template<class F>static bool rejects(F f){try{f();return false;}catch(const std::exception&){return true;}}
static std::string hex(const SnapshotDigestV1& d){std::string s;for(auto b:d){s+="0123456789abcdef"[b>>4];s+="0123456789abcdef"[b&15];}return s;}
int main(){
  sqlite3* raw=nullptr;if(sqlite3_open(":memory:",&raw)!=SQLITE_OK){if(raw)sqlite3_close(raw);throw std::runtime_error("open");}
  std::unique_ptr<sqlite3,decltype(&sqlite3_close)> db(raw,sqlite3_close);
  auto sql=[&](const char* q){if(sqlite3_exec(raw,q,nullptr,nullptr,nullptr)!=SQLITE_OK)throw std::runtime_error(sqlite3_errmsg(raw));};
  const JournalBaseV2 zero{0,journal_genesis_v2("t","a","s","line")};
  auto extend=[&](JournalBaseV2 b,std::uint64_t v){return journal_extend_v2(raw,"t","a","s","line",b,v);};
  sql("CREATE TABLE durable_events(tenant TEXT,actor TEXT,slot TEXT,version INTEGER,schema INTEGER,payload BLOB,PRIMARY KEY(tenant,actor,slot,version)); INSERT INTO durable_events VALUES('t','a','s',1,7,X'616263'),('t','a','s',2,8,X''),('t','a','s',3,9,X'aa'),('u','a','s',1,7,X'ff')");
  require(rejects([&]{extend(zero,3);}),"transaction required");
  sql("BEGIN IMMEDIATE");
  const auto whole=extend(zero,3);
  require(hex(whole)=="e32f80ece7c131cfcad78001d6fc139d2228c38849dc20c19636e97b6e089a18","independent chain vector");
  require(hex(snapshot_digest_v2("t","a","s","line",3,1,whole,{0,255}))=="a55eae846776bc9799fa7460aaa98af7b3c09bd62bb47244df70ef9268fefe02","independent snapshot vector");
  require(extend(zero,0)==zero.anchor,"genesis");
  for(std::uint64_t cut=0;cut<=3;++cut){JournalBaseV2 b{cut,extend(zero,cut)};require(extend(b,3)==whole,"partition invariance");}
  const JournalBaseV2 b{2,extend(zero,2)};
  const auto digest=journal_base_digest_v2("t","a","s","line",b);
  require(digest!=journal_base_digest_v2("t","a","s","other",b),"timeline binding");
  require(digest!=journal_base_digest_v2("u","a","s","line",b),"tenant binding");
  require(digest!=journal_base_digest_v2("t","b","s","line",b),"actor binding");
  require(digest!=journal_base_digest_v2("t","a","x","line",b),"slot binding");
  require(digest!=journal_base_digest_v2("t","a","s","line",{1,b.anchor}),"version binding");
  require(digest!=journal_base_digest_v2("t","a","s","line",{2,{}}),"anchor binding");
  require(rejects([&]{extend({0,{}},3);}),"wrong genesis");
  require(rejects([&]{extend(b,1);}),"backwards range");
  require(rejects([&]{extend(b,16387);}),"count bound");
  require(rejects([&]{extend(b,4);}),"missing tail");
  sql("DELETE FROM durable_events WHERE tenant='t' AND version<=2");
  require(extend(b,3)==whole,"resume after prefix deletion");
  require(rejects([&]{extend(zero,3);}),"cannot silently use genesis after deletion");
  sql("UPDATE durable_events SET payload=X'bb' WHERE tenant='t' AND version=3");require(extend(b,3)!=whole,"suffix corruption changes digest");
  sql("UPDATE durable_events SET payload='bad' WHERE tenant='t' AND version=3");require(rejects([&]{extend(b,3);}),"text rejected");
  sql("UPDATE durable_events SET payload=X'aa',schema=0 WHERE tenant='t' AND version=3");require(rejects([&]{extend(b,3);}),"schema rejected");
  sql("ROLLBACK; BEGIN IMMEDIATE");require(extend(zero,3)==whole,"rollback restores chain");
  // Logical version can advance beyond the v1 absolute cap after reclamation.
  sql("INSERT INTO durable_events VALUES('t','a','s',16385,1,X'01')");
  const JournalBaseV2 high{16384,whole};
  const auto advanced=extend(high,16385);require(advanced!=whole,"absolute version above v1 cap");
  require(snapshot_digest_v2("t","a","s","line",16385,1,advanced,{})!=SnapshotDigestV1{},"high-version snapshot");
  require(rejects([&]{extend({static_cast<std::uint64_t>(INT64_MAX),whole},static_cast<std::uint64_t>(INT64_MAX)+1);}),"version exhaustion");
  sql("ROLLBACK; BEGIN IMMEDIATE; WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<1025) INSERT INTO durable_events SELECT 't','a','large',i,1,zeroblob(65536) FROM n");
  require(rejects([&]{journal_extend_v2(raw,"t","a","large","line",{0,journal_genesis_v2("t","a","large","line")},1025);}),"byte work bound");
  sql("ROLLBACK");
  std::cout<<"FORGE_JOURNAL_CHAIN_HOST_PASS|checks="<<checks<<"|guest_atto=0\n";
}
