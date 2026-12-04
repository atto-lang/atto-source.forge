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
  sqlite3* db=nullptr;
  if(sqlite3_open(path.c_str(),&db)!=SQLITE_OK){if(db)sqlite3_close(db);throw std::runtime_error("open");}
  const auto rc=sqlite3_exec(db,q,nullptr,nullptr,nullptr);sqlite3_close(db);
  if(rc!=SQLITE_OK)throw std::runtime_error("fixture SQL");
}
int main(){
  char name[]="/tmp/forge-producer-XXXXXX";const char* dir=mkdtemp(name);
  if(!dir)throw std::runtime_error("mkdtemp");
  const std::string path=std::string(dir)+"/producer.sqlite";
  const Identity id{"t","a","main"},other{"u","a","main"};
  const std::vector<Event> events{{1,{7}},{2,{8}}};
  const std::vector<OutboxEffect> effects{{"sink",{1}},{"sink",{2}}};
  try{
    {
      SqliteCommandInbox s(path),t(path);s.grant_epoch("t","a",1);s.begin_activation(id,1,0);
      require(rejects([&]{s.inspect_producer_command(id,1,1,"line","p",1,{});}),"unknown producer");
      require(s.register_producer(id,1,1,"line","p").accepted==0,"register");
      require(s.register_producer(id,1,1,"line","q").settled==0,"second producer");
      require(rejects([&]{s.register_producer(id,1,1,"other","r");}),"timeline pinned");
      require(s.inspect_producer_command(id,1,1,"line","p",2,{}).status==A::Gap,"gap");
      require(s.inspect_producer_command(id,1,1,"line","p",1,{3}).status==A::Next,"next");
      require(rejects([&]{s.commit_command(id,1,"@seq:p:1",0,{},events,{},1);}),"legacy namespace cannot alias");
      auto submit=[&](SqliteCommandInbox& store){return store.commit_producer_command(id,1,1,"line","p",1,0,{3},events,{4},effects);};
      auto a=std::async(std::launch::async,[&]{return submit(s);});
      auto b=std::async(std::launch::async,[&]{return submit(t);});
      auto x=a.get(),y=b.get();
      require((x.status==A::Committed&&y.status==A::Duplicate)||(y.status==A::Committed&&x.status==A::Duplicate),"one concurrent commit");
      require(x.receipt&&y.receipt&&x.receipt->last_version==2&&y.receipt->reply==std::vector<std::uint8_t>{4},"same original receipt");
      require(s.pending_outbox(id,1,1,16).size()==2,"one effect batch");
      require(rejects([&]{s.inspect_producer_command(id,1,1,"line","p",1,{9});}),"changed request");
      require(s.commit_producer_command(id,1,1,"line","p",3,2,{},events,{}).status==A::Gap,"commit gap");
      require(s.commit_producer_command(id,1,1,"line","q",1,2,{},events,{}).status==A::Committed,"interleaved second producer");
      require(rejects([&]{s.settle_producer(id,1,1,"line","p",0,1);}),"no snapshot");
      require(rejects([&]{s.save_snapshot(id,1,1,"other",4,1,{});}),"snapshot timeline");
      s.save_snapshot(id,1,1,"line",4,1,{5});
      require(rejects([&]{s.settle_producer(id,1,1,"line","p",0,1);}),"pending effects");
      require(s.ack_outbox(id,1,1,{1,0},{1})==OutboxAck::Recorded,"first ack");
      require(s.ack_outbox(id,1,1,{1,1},{2})==OutboxAck::Recorded,"second ack");
    }
    // An absent final effect must not masquerade as an effect-free turn.
    raw(path,"DELETE FROM durable_outbox_v1 WHERE first_version=1 AND ordinal=1");
    {
      SqliteCommandInbox s(path);
      require(rejects([&]{s.settle_producer(id,1,1,"line","p",0,1);}),"manifest detects missing effect");
      require(s.register_producer(id,1,1,"line","p").settled==0,"failed settlement atomic");
    }
    raw(path,"INSERT INTO durable_outbox_v1 VALUES('t','a','main',1,1,'sink',X'02',X'02')");
    {
      SqliteCommandInbox s(path);
      require(s.settle_producer(id,1,1,"line","p",0,1).settled==1,"settle verified receipt");
      require(s.settle_producer(id,1,1,"line","p",0,1).settled==1,"settlement retry");
      require(s.inspect_producer_command(id,1,1,"line","p",1,{99}).status==A::Expired,"stable expired");
      require(s.commit_producer_command(id,1,1,"line","p",1,4,{},events,{}).status==A::Expired,"expired cannot commit");
      require(s.inspect_producer_command(id,1,1,"line","q",1,{}).status==A::Duplicate,"other stream unaffected");
      require(s.commit_producer_command(id,1,1,"line","p",2,4,{},events,{}).status==A::Committed,"next sequence");
      require(rejects([&]{s.settle_producer(id,1,1,"line","p",1,2);}),"snapshot too old");
      s.save_snapshot(id,1,1,"line",6,1,{6});
      require(rejects([&]{s.settle_producer(id,1,1,"line","p",0,2);}),"stale CAS");
      require(s.settle_producer(id,1,1,"line","p",1,2).settled==2,"second settlement");
      s.retire_activation(id,1,1);s.begin_activation(id,1,1);
      require(rejects([&]{s.inspect_producer_command(id,1,1,"line","p",2,{});}),"retired read");
      require(s.inspect_producer_command(id,1,2,"line","p",2,{}).status==A::Expired,"replacement retains floor");
      s.grant_epoch("u","a",1);s.begin_activation(other,1,0);
      require(s.register_producer(other,1,1,"line","p").accepted==0,"tenant isolation");
    }
    {
      SqliteCommandInbox s(path);
      require(s.register_producer(id,1,2,"line","p").settled==2,"reopen floor");
      require(s.commit_producer_command(id,1,2,"line","p",3,6,{},events,{}).status==A::Committed,"resume after reopen");
      require(s.load_snapshot(id,1,2,"line")->version==6,"retained journal prefix");
    }
    std::cout<<"FORGE_PRODUCER_PROVIDER_HOST_PASS|checks="<<checks<<"|guest_atto=0\n";
  }catch(...){std::filesystem::remove_all(dir);throw;}
  std::filesystem::remove_all(dir);
}
