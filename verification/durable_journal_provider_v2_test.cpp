// Full provider integration; not guest execution.
#include "runtime/durable_command_inbox_v1.hpp"
#include <cstdlib>
#include <filesystem>
#include <future>
#include <iostream>
using namespace oresforge::runtime::durable;
using A=ProducerAdmissionV1;
static unsigned checks=0;
static void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);++checks;}
template<class F>static bool rejects(F f){try{f();return false;}catch(const std::exception&){return true;}}
static void raw(const std::string& path,const char* q){
  sqlite3* db=nullptr;if(sqlite3_open(path.c_str(),&db)!=SQLITE_OK){if(db)sqlite3_close(db);throw std::runtime_error("open");}
  const auto rc=sqlite3_exec(db,q,nullptr,nullptr,nullptr);sqlite3_close(db);if(rc!=SQLITE_OK)throw std::runtime_error("fixture SQL");
}
static int count(const std::string& path,const char* q){
  sqlite3* db=nullptr;if(sqlite3_open(path.c_str(),&db)!=SQLITE_OK){if(db)sqlite3_close(db);throw std::runtime_error("open");}
  sqlite3_stmt* st=nullptr;if(sqlite3_prepare_v2(db,q,-1,&st,nullptr)!=SQLITE_OK){if(st)sqlite3_finalize(st);sqlite3_close(db);throw std::runtime_error("prepare");}
  const int rc=sqlite3_step(st);const auto n=rc==SQLITE_ROW?sqlite3_column_int(st,0):-1;
  sqlite3_finalize(st);sqlite3_close(db);if(n<0)throw std::runtime_error("count");return n;
}
int main(){
  char name[]="/tmp/forge-journal-provider-XXXXXX";const char* dir=mkdtemp(name);if(!dir)throw std::runtime_error("mkdtemp");
  const std::string path=std::string(dir)+"/provider.sqlite";
  const Identity id{"t","a","s"},other{"u","a","s"};
  const std::vector<Event> events{{1,{7}},{2,{8}}};
  SnapshotDigestV1 saved{};
  try{
    {
      SqliteCommandInbox s(path);s.grant_epoch("t","a",1);s.begin_activation(id,1,0);
      s.register_producer(id,1,1,"line","p");s.register_producer(id,1,1,"line","q");
      const auto empty=s.load_recovery_bundle(id,1,1,"line");
      require(empty.head==0&&!empty.snapshot&&empty.tail.empty(),"empty recovery");
      require(rejects([&]{s.enable_incremental_journal(id,1,1,"line");}),"snapshot required");
      require(s.commit_producer_command(id,1,1,"line","p",1,0,{},events,{},{{"sink",{1}}}).status==A::Committed,"p1");
      const auto genesis=s.load_recovery_bundle(id,1,1,"line");
      require(genesis.head==2&&!genesis.snapshot&&genesis.tail.size()==2,"genesis recovery");
      s.save_snapshot(id,1,1,"line",2,1,{2});
      require(s.commit_producer_command(id,1,1,"line","q",1,2,{},events,{}).status==A::Committed,"q1");
      require(rejects([&]{s.enable_incremental_journal(id,1,1,"line");}),"old snapshot cannot migrate");
      require(s.commit_producer_command(id,1,1,"line","p",2,4,{},events,{}).status==A::Committed,"p2");
      const auto v1=s.save_snapshot(id,1,1,"line",6,1,{6});
      require(rejects([&]{s.truncate_journal(id,1,1,"line",0,2);}),"explicit migration required");
      const auto v2=s.enable_incremental_journal(id,1,1,"line");
      saved=v2.digest;
      require(v2.version==6&&v2.state==v1.state&&v2.digest!=v1.digest,"one-way format migration");
      require(s.enable_incremental_journal(id,1,1,"line").digest==saved,"migration retry");
      require(rejects([&]{s.truncate_journal(id,1,1,"line",0,2);}),"live receipt pins prefix");
      require(s.ack_outbox(id,1,1,{1,0},{9})==OutboxAck::Recorded,"effect settlement");
      s.settle_producer(id,1,1,"line","p",0,2);
      s.compact_producer_receipts(id,1,1,"line","p",0,2);
      require(rejects([&]{s.truncate_journal(id,1,1,"line",0,4);}),"other producer pins prefix");
      require(rejects([&]{s.truncate_journal(id,1,1,"line",0,7);}),"snapshot coverage");
      s.grant_epoch("u","a",1);s.begin_activation(other,1,0);
      require(s.commit_command(other,1,"other",0,{},events,{},1).last_version==2,"other tenant");
    }
    raw(path,"CREATE TRIGGER truncation_fault BEFORE UPDATE ON durable_journal_base_v2 BEGIN SELECT RAISE(ABORT,'injected'); END");
    {SqliteCommandInbox s(path);require(rejects([&]{s.truncate_journal(id,1,1,"line",0,2);}),"rollback after deletion");require(s.load_snapshot(id,1,1,"line")->digest==saved,"snapshot survives");}
    require(count(path,"SELECT count(*) FROM durable_events WHERE tenant='t'")==6,"deletion rolled back");
    raw(path,"DROP TRIGGER truncation_fault");
    {
      SqliteCommandInbox s(path),t(path);
      auto cut=[&](SqliteCommandInbox& store){return store.truncate_journal(id,1,1,"line",0,2);};
      auto a=std::async(std::launch::async,[&]{return cut(s);});
      auto b=std::async(std::launch::async,[&]{return cut(t);});
      const auto x=a.get(),y=b.get();
      require(x.version==2&&y.version==2&&x.anchor==y.anchor,"one truncation and retry");
      require(s.load_snapshot(id,1,1,"line")->digest==saved,"same snapshot digest");
      require(s.inspect_producer_command(id,1,1,"line","p",1,{}).status==A::Expired,"expired after prefix deletion");
      require(s.inspect_producer_command(id,1,1,"line","q",1,{}).receipt->last_version==4,"live receipt remains valid");
      require(rejects([&]{s.truncate_journal(id,1,1,"line",0,3);}),"stale base CAS");
      s.settle_producer(id,1,1,"line","q",0,1);s.compact_producer_receipts(id,1,1,"line","q",0,1);
      require(s.truncate_journal(id,1,1,"line",2,6).version==6,"fully reclaim prefix");
      require(s.load_snapshot(id,1,1,"line")->digest==saved,"empty suffix verified");
      require(s.commit_producer_command(id,1,1,"line","p",3,6,{},events,{}).receipt->last_version==8,"logical head never resets");
      const auto bundle=s.load_recovery_bundle(id,1,1,"line");
      require(bundle.head==8&&bundle.snapshot&&bundle.snapshot->version==6&&bundle.tail.size()==2&&bundle.tail[0].version==7&&bundle.tail[1].version==8,"recover after prefix truncation");
      require(s.recovery_head_current(id,1,1,"line",8)&&!s.recovery_head_current(id,1,1,"line",6),"head recheck");
      require(s.save_snapshot(id,1,1,"line",8,1,{8}).version==8,"incremental snapshot after reclamation");
      s.settle_producer(id,1,1,"line","p",2,3);s.compact_producer_receipts(id,1,1,"line","p",2,3);
      s.retire_activation(id,1,1);s.begin_activation(id,1,1);
      require(rejects([&]{s.truncate_journal(id,1,1,"line",6,8);}),"retired generation");
      require(s.truncate_journal(id,1,2,"line",6,8).version==8,"replacement truncation");
    }
    {
      SqliteCommandInbox s(path);
      require(s.load_snapshot(id,1,2,"line")->state==std::vector<std::uint8_t>{8},"reopen snapshot state");
      require(rejects([&]{s.recovery_head_current(id,1,1,"line",8);}),"stale recovery authority");
      const auto recovered=s.load_recovery_bundle(id,1,2,"line");
      require(recovered.head==8&&recovered.snapshot&&recovered.tail.empty(),"replacement recovery");
      require(s.commit_command(id,1,"legacy",8,{},events,{},2).last_version==10,"legacy append");
      s.save_snapshot(id,1,2,"line",10,1,{10});
      require(rejects([&]{s.truncate_journal(id,1,2,"line",8,10);}),"legacy reference pins");
      require(s.resolve(id,1,"legacy",{},2)->last_version==10,"legacy replay retained");
      require(s.resolve(other,1,"other",{},1)->last_version==2,"foreign receipt");
    }
    require(count(path,"SELECT count(*) FROM durable_events WHERE tenant='t'")==2,"retained tail only");
    require(count(path,"SELECT count(*) FROM durable_events WHERE tenant='u'")==2,"foreign journal untouched");
    raw(path,"UPDATE durable_journal_base_v2 SET anchor=zeroblob(32) WHERE tenant='t'");
    {SqliteCommandInbox s(path);require(rejects([&]{s.load_snapshot(id,1,2,"line");}),"base corruption rejected");}
    std::cout<<"FORGE_JOURNAL_PROVIDER_HOST_PASS|checks="<<checks<<"|guest_atto=0\n";
  }catch(...){std::filesystem::remove_all(dir);throw;}
  std::filesystem::remove_all(dir);
}
