// Full provider compaction regression; not guest execution.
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
static int query(const std::string& path,const char* q){
  sqlite3* db=nullptr;if(sqlite3_open(path.c_str(),&db)!=SQLITE_OK){if(db)sqlite3_close(db);throw std::runtime_error("open");}
  sqlite3_stmt* p=nullptr;
  if(sqlite3_prepare_v2(db,q,-1,&p,nullptr)!=SQLITE_OK){if(p)sqlite3_finalize(p);sqlite3_close(db);throw std::runtime_error("prepare");}
  const auto rc=sqlite3_step(p);const auto n=rc==SQLITE_ROW?sqlite3_column_int(p,0):-1;
  sqlite3_finalize(p);sqlite3_close(db);if(n<0)throw std::runtime_error("query");return n;
}
static void raw(const std::string& path,const char* q){
  sqlite3* db=nullptr;if(sqlite3_open(path.c_str(),&db)!=SQLITE_OK){if(db)sqlite3_close(db);throw std::runtime_error("open");}
  const auto rc=sqlite3_exec(db,q,nullptr,nullptr,nullptr);sqlite3_close(db);if(rc!=SQLITE_OK)throw std::runtime_error("fixture SQL");
}
int main(){
  char name[]="/tmp/forge-compaction-provider-XXXXXX";const char* dir=mkdtemp(name);if(!dir)throw std::runtime_error("mkdtemp");
  const std::string path=std::string(dir)+"/provider.sqlite";
  const Identity id{"t","a","main"},other{"u","a","main"};
  const std::vector<Event> events{{1,{7}},{2,{8}}};
  const std::vector<OutboxEffect> effects(16,{"sink",{1}});
  SnapshotDigestV1 digest{};
  try{
    {
      SqliteCommandInbox s(path);s.grant_epoch("t","a",1);s.begin_activation(id,1,0);
      s.register_producer(id,1,1,"line","p");s.register_producer(id,1,1,"line","q");
      require(s.commit_command(id,1,"legacy",0,{},events,{},1).last_version==2,"legacy");
      require(s.commit_producer_command(id,1,1,"line","q",1,2,{},events,{}).status==A::Committed,"other producer");
      require(s.schedule_timer(id,1,"timer",0,{},1)==SqliteCommandInbox::TimerStatus::Scheduled,"timer");
      require(s.enqueue_timer(id,1,"timer",0,1)==SqliteCommandInbox::TimerStatus::Queued,"enqueue");
      require(s.consume_timer(id,1,"timer",4,events,{3},1).last_version==6,"timer receipt");
      for(unsigned i=1;i<=16;++i)
        require(s.commit_producer_command(id,1,1,"line","p",i,6+2*(i-1),{9},events,{4},effects).status==A::Committed,"fill slot outbox");
      require(rejects([&]{s.commit_producer_command(id,1,1,"line","p",17,38,{9},events,{},effects);}),"outbox quota");
      require(s.register_producer(id,1,1,"line","p").accepted==16,"quota rollback");
      require(rejects([&]{s.compact_producer_receipts(id,1,1,"line","p",0,1);}),"unsettled rejected");
      digest=s.save_snapshot(id,1,1,"line",38,1,{7}).digest;
      for(unsigned i=1;i<=16;++i)for(unsigned j=0;j<16;++j)
        require(s.ack_outbox(id,1,1,{7+2*(i-1),j},{5})==OutboxAck::Recorded,"ack effects");
      require(s.settle_producer(id,1,1,"line","p",0,16).settled==16,"settle");
      require(rejects([&]{s.compact_producer_receipts(id,1,1,"other","p",0,1);}),"timeline denied");
      require(rejects([&]{s.compact_producer_receipts(id,1,1,"line","p",0,17);}),"cannot exceed floor");
      s.grant_epoch("u","a",1);s.begin_activation(other,1,0);s.register_producer(other,1,1,"line","p");
      require(s.commit_producer_command(other,1,1,"line","p",1,0,{},events,{},effects).status==A::Committed,"other tenant");
    }
    // A conflicting receipt must prevent deletion even though all effects settled.
    raw(path,"UPDATE durable_command_inbox SET first_version=7,last_version=8 WHERE tenant='t' AND op='legacy'");
    {SqliteCommandInbox s(path);require(rejects([&]{s.compact_producer_receipts(id,1,1,"line","p",0,1);}),"shared command range");}
    raw(path,"UPDATE durable_command_inbox SET first_version=1,last_version=2 WHERE tenant='t' AND op='legacy'; UPDATE durable_timers_v1 SET first_version=7,last_version=8 WHERE tenant='t' AND timer='timer'");
    {SqliteCommandInbox s(path);require(rejects([&]{s.compact_producer_receipts(id,1,1,"line","p",0,1);}),"shared timer range");}
    raw(path,"UPDATE durable_timers_v1 SET first_version=5,last_version=6 WHERE tenant='t' AND timer='timer'; CREATE TRIGGER compaction_fault BEFORE DELETE ON durable_producer_turns_v1 WHEN OLD.sequence=2 AND OLD.producer='p' BEGIN SELECT RAISE(ABORT,'injected'); END");
    {SqliteCommandInbox s(path);require(rejects([&]{s.compact_producer_receipts(id,1,1,"line","p",0,2);}),"late batch rollback");}
    require(query(path,"SELECT count(*) FROM durable_outbox_v1 WHERE tenant='t'")==256,"all effects restored");
    require(query(path,"SELECT count(*) FROM durable_command_inbox WHERE tenant='t'")==18,"all receipts restored");
    require(query(path,"SELECT count(*) FROM durable_producer_compaction_v1")==0,"cursor rolled back");
    raw(path,"DROP TRIGGER compaction_fault; UPDATE durable_snapshots_v1 SET state=X'08' WHERE tenant='t'");
    {SqliteCommandInbox s(path);require(rejects([&]{s.compact_producer_receipts(id,1,1,"line","p",0,2);}),"corrupt snapshot denied");}
    raw(path,"UPDATE durable_snapshots_v1 SET state=X'07' WHERE tenant='t'");
    {
      SqliteCommandInbox s(path),t(path);
      s.retire_activation(id,1,1);s.begin_activation(id,1,1);
      require(rejects([&]{s.compact_producer_receipts(id,1,1,"line","p",0,2);}),"retired activation");
      auto run=[&](SqliteCommandInbox& store){return store.compact_producer_receipts(id,1,2,"line","p",0,16);};
      auto a=std::async(std::launch::async,[&]{return run(s);});auto b=std::async(std::launch::async,[&]{return run(t);});
      const auto x=a.get(),y=b.get();
      require(x.through==16&&y.through==16&&x.commands+y.commands==16&&x.effects+y.effects==256,"one compaction, one retry");
      require(s.compact_producer_receipts(id,1,2,"line","p",0,16).commands==0,"lost receipt retry");
      require(rejects([&]{s.compact_producer_receipts(id,1,2,"line","p",0,15);}),"cursor cannot regress");
      require(s.inspect_producer_command(id,1,2,"line","p",1,{9}).status==A::Expired,"expired after deletion");
      require(s.commit_producer_command(id,1,2,"line","p",16,38,{9},events,{}).status==A::Expired,"expired commit denied");
      require(rejects([&]{s.ack_outbox(id,1,2,{7,0},{5});}),"late ack missing fails closed");
      require(s.inspect_producer_command(id,1,2,"line","q",1,{}).status==A::Duplicate,"other producer receipt");
      require(s.resolve(id,1,"legacy",{},2)->last_version==2,"legacy receipt");
      require(s.resolve_timer_receipt(id,1,"timer",2)->reply==std::vector<std::uint8_t>{3},"timer receipt");
      require(s.load_snapshot(id,1,2,"line")->digest==digest,"snapshot unchanged");
      require(s.pending_outbox(other,1,1,16).size()==16,"other tenant effects");
      require(s.commit_producer_command(id,1,2,"line","p",17,38,{9},events,{},effects).status==A::Committed,"reclaimed outbox capacity");
    }
    {
      SqliteCommandInbox s(path);
      require(s.register_producer(id,1,2,"line","p").settled==16,"persisted settlement");
      require(s.inspect_producer_command(id,1,2,"line","p",1,{9}).status==A::Expired,"reopen expired");
      require(s.inspect_producer_command(id,1,2,"line","p",17,{9}).receipt->last_version==40,"new receipt");
      require(s.load_snapshot(id,1,2,"line")->digest==digest,"reopen snapshot");
    }
    require(query(path,"SELECT count(*) FROM durable_events WHERE tenant='t'")==40,"journal retained");
    require(query(path,"SELECT count(*) FROM durable_command_inbox WHERE tenant='t'")==3,"receipt capacity reclaimed");
    require(query(path,"SELECT count(*) FROM durable_producer_turns_v1 WHERE tenant='t'")==2,"manifest capacity reclaimed");
    require(query(path,"SELECT count(*) FROM durable_outbox_v1 WHERE tenant='t'")==16,"outbox capacity reclaimed");
    raw(path,"DELETE FROM durable_producers_v1 WHERE tenant='t' AND producer='p'");
    {SqliteCommandInbox s(path);require(rejects([&]{s.register_producer(id,1,2,"line","p");}),"orphan cursor prevents reuse");}
    std::cout<<"FORGE_COMPACTION_PROVIDER_HOST_PASS|checks="<<checks<<"|guest_atto=0\n";
  }catch(...){std::filesystem::remove_all(dir);throw;}
  std::filesystem::remove_all(dir);
}
