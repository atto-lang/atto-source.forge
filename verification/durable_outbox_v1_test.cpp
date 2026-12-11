#include "runtime/durable_command_inbox_v1.hpp"
#include <cstdlib>
#include <filesystem>
#include <future>
#include <iostream>
using namespace oresforge::runtime::durable;
static unsigned checks=0;
static void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);++checks;}
template<class F>static bool rejects(F f){try{f();return false;}catch(const std::exception&){return true;}}
static std::vector<std::uint8_t> b(const std::string& s){return {s.begin(),s.end()};}
static void raw(const std::string& path,const char* query){
  sqlite3* db=nullptr;
  if(sqlite3_open(path.c_str(),&db)!=SQLITE_OK){if(db)sqlite3_close(db);throw std::runtime_error("raw open");}
  const auto rc=sqlite3_exec(db,query,nullptr,nullptr,nullptr);sqlite3_close(db);
  if(rc!=SQLITE_OK)throw std::runtime_error("raw query");
}
int main(){
  char name[]="/tmp/forge-outbox-XXXXXX";const char* dir=mkdtemp(name);
  if(!dir)throw std::runtime_error("mkdtemp");
  const std::string path=std::string(dir)+"/outbox.sqlite";
  const Identity id{"tenant","actor","main"},other{"other","actor","main"};
  const std::vector<Event> events{{1,b("event")}};
  const std::vector<OutboxEffect> effects{{"sink",b("one")},{"sink",b("two")}};
  using S=SqliteCommandInbox::TimerStatus;
  try{
    {
      SqliteCommandInbox s(path);s.grant_epoch(id.tenant,id.actor,1);
      require(rejects([&]{s.commit_command(id,1,"legacy",0,b("cmd"),events,{},0,effects);}),"legacy outbox denied");
      require(!s.resolve(id,1,"legacy",b("cmd")),"legacy rollback");
      require(s.begin_activation(id,1,0).generation==1,"activation");
      require(rejects([&]{s.commit_command(id,1,"bad",0,b("cmd"),events,{},1,{{"",{}}});}),"invalid effect");
      require(!s.resolve(id,1,"bad",b("cmd"),1),"invalid effect rollback");
      require(s.commit_command(id,1,"op",0,b("cmd"),events,b("reply"),1,effects).last_version==1,"atomic command");
      auto list=s.pending_outbox(id,1,1,16);
      require(list.size()==2&&list[0].id.first_version==1&&list[0].id.ordinal==0&&list[1].id.ordinal==1,"ordered stable ids");
      require(list[0].effect.destination=="sink"&&list[0].effect.payload==b("one"),"effect roundtrip");
      require(s.commit_command(id,1,"op",0,b("cmd"),events,b("wrong"),1,{{"other",b("changed")}}).duplicate,"duplicate");
      require(s.pending_outbox(id,1,1,16).size()==2,"duplicate no effects");
      require(rejects([&]{s.ack_outbox(id,1,1,{1,2},b("receipt"));}),"unknown ack");
      require(rejects([&]{s.ack_outbox(id,1,1,{1,0},{});}),"empty ack");
      require(s.ack_outbox(id,1,1,{1,0},b("receipt"))==OutboxAck::Recorded,"ack");
      require(s.ack_outbox(id,1,1,{1,0},b("receipt"))==OutboxAck::Duplicate,"ack retry");
      require(rejects([&]{s.ack_outbox(id,1,1,{1,0},b("different"));}),"conflict");
      require(s.pending_outbox(id,1,1,1)[0].id.ordinal==1,"excludes acked");
      require(s.schedule_timer(id,1,"timer",0,{},1)==S::Scheduled,"timer setup");
      require(s.enqueue_timer(id,1,"timer",0,1)==S::Queued,"timer enqueue");
      require(!s.resolve_timer_receipt(id,1,"timer",1),"queued has no acknowledgement");
    }
    raw(path,"CREATE TRIGGER outbox_fault BEFORE INSERT ON durable_outbox_v1 WHEN NEW.ordinal=1 BEGIN SELECT RAISE(ABORT,'injected'); END");
    {
      SqliteCommandInbox s(path);
      require(rejects([&]{s.consume_timer(id,1,"timer",1,events,b("timer"),1,effects);}),"injected failure");
      require(s.list_timers(id,1,1)[0].status==S::Queued,"timer rolled back");
      require(s.pending_outbox(id,1,1,16).size()==1,"partial insert rolled back");
    }
    raw(path,"DROP TRIGGER outbox_fault");
    {
      SqliteCommandInbox s(path);
      require(s.consume_timer(id,1,"timer",1,events,b("timer"),1,effects).last_version==2,"timer atomic commit");
      require(s.consume_timer(id,1,"timer",1,events,b("wrong"),1,effects).duplicate,"timer replay");
      const auto receipt=s.resolve_timer_receipt(id,1,"timer",1);
      require(receipt&&receipt->duplicate&&receipt->last_version==2&&receipt->reply==b("timer"),"read-only original timer ack");
      require(s.pending_outbox(id,1,1,16).size()==3,"timer duplicate no effects");
      s.retire_activation(id,1,1);require(s.begin_activation(id,1,1).generation==2,"replacement");
      require(rejects([&]{s.ack_outbox(id,1,1,{1,1},b("late"));}),"old ack denied");
      require(rejects([&]{s.pending_outbox(id,1,1,16);}),"old read denied");
      require(rejects([&]{s.resolve_timer_receipt(id,1,"timer",1);}),"old timer ack lookup denied");
      require(s.resolve_timer_receipt(id,1,"timer",2)->reply==b("timer"),"replacement reconciles original timer ack");
      require(rejects([&]{s.commit_command(id,1,"stale",2,{},events,{},1,effects);}),"old publication denied");
      s.grant_epoch(other.tenant,other.actor,1);s.begin_activation(other,1,0);
      require(s.pending_outbox(other,1,1,16).empty(),"tenant isolation");
      require(rejects([&]{s.ack_outbox(other,1,1,{1,1},b("receipt"));}),"foreign ack");
      SqliteCommandInbox t(path);
      auto a=std::async(std::launch::async,[&]{return s.ack_outbox(id,1,2,{1,1},b("receipt"));});
      auto d=std::async(std::launch::async,[&]{return t.ack_outbox(id,1,2,{1,1},b("receipt"));});
      require(a.get()!=d.get(),"one ack commit one duplicate");
      require(s.pending_outbox(id,1,2,16).size()==2,"pending after ack");
      const std::vector<OutboxEffect> block(16,{"sink",{}});
      for(unsigned i=0;i<15;++i)require(s.commit_command(id,1,"fill"+std::to_string(i),2+i,{},events,{},2,block).last_version==3+i,"fill quota");
      const std::vector<OutboxEffect> tail(12,{"sink",{}});
      require(s.commit_command(id,1,"tail",17,{},events,{},2,tail).last_version==18,"exact quota");
      require(rejects([&]{s.commit_command(id,1,"overflow",18,{},events,{},2,{{"sink",{}}});}),"full rollback");
      require(!s.resolve(id,1,"overflow",{},2),"overflow no receipt");
      require(s.commit_command(id,1,"noeffect",18,{},events,{},2).last_version==19,"full allows no-effect");
      require(s.pending_outbox(id,1,2,16).size()==16,"bounded read");
    }
    std::filesystem::remove_all(dir);
  }catch(...){std::filesystem::remove_all(dir);throw;}
  std::cout<<"FORGE_OUTBOX_HOST_PASS|checks="<<checks<<"|guest_atto=0\n";
}
