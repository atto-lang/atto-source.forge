#include "runtime/durable_journal_chain_v2.hpp"
#include <iostream>
using namespace oresforge::runtime::durable;
int main(){
 sqlite3* raw=nullptr;if(sqlite3_open(":memory:",&raw)!=SQLITE_OK)return 1;
 std::unique_ptr<sqlite3,decltype(&sqlite3_close)> db(raw,sqlite3_close);
 if(sqlite3_exec(raw,"CREATE TABLE durable_events(tenant TEXT,actor TEXT,slot TEXT,version INTEGER,schema INTEGER,payload BLOB,PRIMARY KEY(tenant,actor,slot,version)); BEGIN IMMEDIATE",nullptr,nullptr,nullptr)!=SQLITE_OK)return 2;
 sqlite3_stmt* st=nullptr;if(sqlite3_prepare_v2(raw,"INSERT INTO durable_events VALUES('t','a','s',?,1,?)",-1,&st,nullptr)!=SQLITE_OK)return 3;
 for(unsigned n=1;n<=1024;++n){unsigned char payload[4]={static_cast<unsigned char>(n>>24),static_cast<unsigned char>(n>>16),static_cast<unsigned char>(n>>8),static_cast<unsigned char>(n)};if(sqlite3_bind_int(st,1,static_cast<int>(n))!=SQLITE_OK||sqlite3_bind_blob(st,2,payload,4,SQLITE_TRANSIENT)!=SQLITE_OK||sqlite3_step(st)!=SQLITE_DONE||sqlite3_reset(st)!=SQLITE_OK)return 4;}
 sqlite3_finalize(st);
 auto anchor=journal_extend_v2(raw,"t","a","s","line",{0,journal_genesis_v2("t","a","s","line")},1024);
 for(auto b:anchor){std::cout<<"0123456789abcdef"[b>>4]<<"0123456789abcdef"[b&15];}std::cout<<'\n';
}
