#include "runtime/durable_recovery_tail_v1.hpp"
#include <iostream>
#include <memory>
using namespace oresforge::runtime::durable;
static unsigned checks=0;
static void require(bool b){if(!b)throw std::runtime_error("recovery witness");++checks;}
template<class F>static bool rejects(F f){try{f();return false;}catch(const std::exception&){return true;}}
int main(){
 sqlite3* raw=nullptr;if(sqlite3_open(":memory:",&raw)!=SQLITE_OK){if(raw)sqlite3_close(raw);return 1;}
 std::unique_ptr<sqlite3,decltype(&sqlite3_close)> db(raw,sqlite3_close);
 auto sql=[&](const char* q){if(sqlite3_exec(raw,q,nullptr,nullptr,nullptr)!=SQLITE_OK)throw std::runtime_error(sqlite3_errmsg(raw));};
 auto read=[&](std::uint64_t after,std::uint64_t head){return read_recovery_tail_v1(raw,"t","a","s",after,head);};
 sql("CREATE TABLE durable_events(tenant TEXT,actor TEXT,slot TEXT,version INTEGER,schema INTEGER,payload BLOB,PRIMARY KEY(tenant,actor,slot,version)); INSERT INTO durable_events VALUES('t','a','s',1,1,X'01'),('t','a','s',2,2,X''),('t','a','s',3,3,X'ff'),('u','a','s',1,1,X'ff')");
 require(rejects([&]{read(0,3);}));sql("BEGIN IMMEDIATE");
 const auto all=read(0,3);require(all.size()==3&&all[0].version==1&&all[2].schema==3&&all[2].payload==std::vector<std::uint8_t>{255});
 require(read(1,3).size()==2&&read(1,3)[0].payload.empty());require(read(3,3).empty());
 require(rejects([&]{read(0,2);}));require(rejects([&]{read(0,4);}));require(rejects([&]{read(4,3);}));require(rejects([&]{read(0,257);}));
 sql("DELETE FROM durable_events WHERE tenant='t' AND version=2");require(rejects([&]{read(0,3);}));sql("ROLLBACK; BEGIN IMMEDIATE");
 sql("UPDATE durable_events SET schema=0 WHERE tenant='t' AND version=2");require(rejects([&]{read(0,3);}));sql("ROLLBACK; BEGIN IMMEDIATE");
 sql("UPDATE durable_events SET payload='x' WHERE tenant='t' AND version=2");require(rejects([&]{read(0,3);}));sql("ROLLBACK; BEGIN IMMEDIATE");
 sql("UPDATE durable_events SET payload=zeroblob(65537) WHERE tenant='t' AND version=2");require(rejects([&]{read(0,3);}));sql("ROLLBACK; BEGIN IMMEDIATE");
 sql("DELETE FROM durable_events WHERE tenant='t' AND version<=2");require(read(2,3).size()==1);require(rejects([&]{read(0,3);}));sql("ROLLBACK; BEGIN IMMEDIATE");
 sql("WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<17) INSERT INTO durable_events SELECT 't','a','big',i,1,zeroblob(65536) FROM n");
 require(rejects([&]{read_recovery_tail_v1(raw,"t","a","big",0,17);}));sql("DELETE FROM durable_events WHERE slot='big' AND version=17");require(read_recovery_tail_v1(raw,"t","a","big",0,16).size()==16);sql("ROLLBACK; BEGIN IMMEDIATE");
 sql("INSERT INTO durable_events VALUES('t','a','high',9223372036854775807,4294967295,X'')");require(read_recovery_tail_v1(raw,"t","a","high",9223372036854775806ULL,9223372036854775807ULL).size()==1);sql("ROLLBACK");
 std::cout<<"FORGE_RECOVERY_TAIL_HOST_PASS|checks="<<checks<<"|guest_atto=0\n";
}
