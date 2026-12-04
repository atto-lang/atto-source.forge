#include "runtime/durable_snapshot_v1.hpp"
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
  auto anchor=[&](std::uint64_t n){return journal_anchor_v1(raw,"t","a","s","line",n);};
  sql("CREATE TABLE durable_events(tenant TEXT,actor TEXT,slot TEXT,version INTEGER,schema INTEGER,payload BLOB,PRIMARY KEY(tenant,actor,slot,version)); INSERT INTO durable_events VALUES('t','a','s',1,7,X'616263'),('t','a','s',2,8,X''),('t','a','s',3,9,X'aa'),('u','a','s',1,7,X'ff')");
  require(rejects([&]{anchor(2);}),"transaction required");
  sql("BEGIN IMMEDIATE");const auto a=anchor(2);
  require(hex(a)=="b6bc1137404944cd1dc82fc05a42cbdfe3a596fcedeb4258700689963a9cd521","cross-language journal golden");
  const std::vector<std::uint8_t> state{0,255};
  auto digest=[&](std::string_view t,std::string_view ac,std::string_view sl,std::string_view line,std::uint64_t v,std::uint32_t schema,const SnapshotDigestV1& h,const std::vector<std::uint8_t>& payload){return snapshot_digest_v1(t,ac,sl,line,v,schema,h,payload);};
  const auto d=digest("t","a","s","line",2,1,a,state);
  require(hex(d)=="15d4320c911dfc404d38905b1524404edd80d8d9f185dfa29171b97873ad85b9","cross-language snapshot golden");
  require(d!=digest("u","a","s","line",2,1,a,state),"tenant bound");
  require(d!=digest("t","b","s","line",2,1,a,state),"actor bound");
  require(d!=digest("t","a","x","line",2,1,a,state),"slot bound");
  require(d!=digest("t","a","s","other",2,1,a,state),"timeline bound");
  require(d!=digest("t","a","s","line",1,1,a,state),"version bound");
  require(d!=digest("t","a","s","line",2,2,a,state),"schema bound");
  require(d!=digest("t","a","s","line",2,1,a,{0,254}),"state bound");
  require(d!=digest("t","a","s","line",2,1,{},state),"anchor bound");
  require(anchor(3)!=a,"prefix bound");
  require(journal_anchor_v1(raw,"t","a","s","other",2)!=a,"journal timeline bound");
  require(rejects([&]{anchor(0);})&&rejects([&]{anchor(16385);}),"version caps");
  require(rejects([&]{anchor(4);}),"missing tail");
  require(rejects([&]{digest("t","a","s","line",2,0,a,state);}),"zero schema");
  require(rejects([&]{digest("t","a","s","line",2,1,a,std::vector<std::uint8_t>(1048577));}),"state cap");
  require(rejects([&]{digest("t","a","s","bad key",2,1,a,state);}),"identity cap");
  sql("UPDATE durable_events SET payload=X'646566' WHERE tenant='t' AND version=1");require(anchor(2)!=a,"changed journal payload");
  sql("UPDATE durable_events SET payload='abc' WHERE tenant='t' AND version=1");require(rejects([&]{anchor(2);}),"text payload rejected");
  sql("UPDATE durable_events SET payload=X'616263',schema=0 WHERE tenant='t' AND version=1");require(rejects([&]{anchor(2);}),"zero event schema");
  sql("UPDATE durable_events SET schema=4294967296 WHERE tenant='t' AND version=1");require(rejects([&]{anchor(2);}),"oversize schema");
  sql("UPDATE durable_events SET schema=7,payload=zeroblob(65537) WHERE tenant='t' AND version=1");require(rejects([&]{anchor(2);}),"oversize event");
  sql("DELETE FROM durable_events WHERE tenant='t' AND version=1");require(rejects([&]{anchor(2);}),"gap rejected");
  sql("ROLLBACK");sql("BEGIN IMMEDIATE");require(anchor(2)==a,"rollback restores anchor");sql("COMMIT");
  sql("BEGIN IMMEDIATE; WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<1025) INSERT INTO durable_events SELECT 't','a','large',i,1,zeroblob(65536) FROM n");
  require(rejects([&]{journal_anchor_v1(raw,"t","a","large","line",1025);}),"bounded journal byte work");sql("ROLLBACK");
  std::cout<<"FORGE_SNAPSHOT_CODEC_HOST_PASS|checks="<<checks<<"|guest_atto=0\n";
}
