// Actual SQLite provider lifecycle, not scheduler or compiled guest execution.
#include "runtime/durable_command_inbox_v1.hpp"
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
using namespace oresforge::runtime::durable;
using A=ProducerAdmissionV1;
static unsigned checks=0;
static void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);++checks;}
template<class F>static bool rejects(F f){try{f();return false;}catch(const std::exception&){return true;}}
static int count(const std::string& path,const char* q){
  sqlite3* db=nullptr;if(sqlite3_open(path.c_str(),&db)!=SQLITE_OK){if(db)sqlite3_close(db);throw std::runtime_error("open");}
  std::unique_ptr<sqlite3,decltype(&sqlite3_close)> d(db,sqlite3_close);
  sqlite3_stmt* st=nullptr;if(sqlite3_prepare_v2(db,q,-1,&st,nullptr)!=SQLITE_OK){if(st)sqlite3_finalize(st);throw std::runtime_error("prepare");}
  std::unique_ptr<sqlite3_stmt,decltype(&sqlite3_finalize)> s(st,sqlite3_finalize);
  if(sqlite3_step(st)!=SQLITE_ROW)throw std::runtime_error("count");
  return sqlite3_column_int(st,0);
}
int main(){
  char name[]="/tmp/forge-long-provider-XXXXXX";const char* dir=mkdtemp(name);if(!dir)throw std::runtime_error("mkdtemp");
  const std::string path=std::string(dir)+"/provider.sqlite";
  const Identity id{"t","a","s"};
  const std::vector<Event> events(200,Event{1,{7}});
  const std::vector<OutboxEffect> effects{{"sink",{1}}};
  std::uint64_t generation=1,head=0;
  SnapshotDigestV1 digest{};
  try{
    auto store=std::make_unique<SqliteCommandInbox>(path);
    store->grant_epoch("t","a",1);store->begin_activation(id,1,0);
    store->register_producer(id,1,generation,"line","p");
    for(std::uint64_t seq=1;seq<=100;++seq){
      const auto old=head;
      auto result=store->commit_producer_command(id,1,generation,"line","p",seq,head,{9},events,{4},effects);
      head+=events.size();
      require(result.status==A::Committed&&result.receipt&&result.receipt->first_version==old+1&&result.receipt->last_version==head,"commit and monotonic head");
      auto bundle=store->load_recovery_bundle(id,1,generation,"line");
      require(bundle.head==head&&bundle.tail.size()==200&&bundle.tail.front().version==old+1&&bundle.tail.back().version==head,"complete recovery tail");
      require((seq==1&&!bundle.snapshot)||(bundle.snapshot&&bundle.snapshot->version==old&&bundle.snapshot->digest==digest),"previous snapshot retained");
      const std::vector<std::uint8_t> state{static_cast<std::uint8_t>(seq)};
      auto snap=store->save_snapshot(id,1,generation,"line",head,1,state);
      if(seq==1)snap=store->enable_incremental_journal(id,1,generation,"line");
      digest=snap.digest;
      require(rejects([&]{store->truncate_journal(id,1,generation,"line",old,head);}),"live receipt pins journal");
      require(store->ack_outbox(id,1,generation,{old+1,0},{5})==OutboxAck::Recorded,"ack");
      require(store->settle_producer(id,1,generation,"line","p",seq-1,seq).settled==seq,"settle");
      const auto reclaimed=store->compact_producer_receipts(id,1,generation,"line","p",seq-1,seq);
      require(reclaimed.through==seq&&reclaimed.commands==1&&reclaimed.effects==1,"reclaim receipt");
      require(store->truncate_journal(id,1,generation,"line",old,head).version==head,"reclaim journal");
      require(store->load_snapshot(id,1,generation,"line")->digest==digest,"snapshot preserved");
      require(store->inspect_producer_command(id,1,generation,"line","p",seq,{9}).status==A::Expired,"expired cannot replay");
      require(count(path,"SELECT count(*) FROM durable_events")==0&&count(path,"SELECT count(*) FROM durable_command_inbox")==0&&count(path,"SELECT count(*) FROM durable_outbox_v1")==0,"bounded retained inventory");
      if(seq%10==0){
        store->retire_activation(id,1,generation);store.reset();
        store=std::make_unique<SqliteCommandInbox>(path);
        const auto retired=generation;generation=store->begin_activation(id,1,retired).generation;
        require(generation==retired+1,"generation advances");
        require(rejects([&]{store->load_recovery_bundle(id,1,retired,"line");}),"retired authority denied");
        auto recovered=store->load_recovery_bundle(id,1,generation,"line");
        require(recovered.head==head&&recovered.snapshot&&recovered.snapshot->state==state&&recovered.snapshot->digest==digest&&recovered.tail.empty(),"reopen recovery");
        const auto p=store->register_producer(id,1,generation,"line","p");
        require(p.accepted==seq&&p.settled==seq,"persistent producer progress");
      }
    }
    require(head==20000,"logical version past legacy cap");
    require(count(path,"SELECT count(*) FROM durable_producers_v1")==1&&count(path,"SELECT count(*) FROM durable_producer_compaction_v1")==1&&count(path,"SELECT count(*) FROM durable_snapshots_v2")==1,"bounded metadata");
    store.reset();
    std::cout<<"FORGE_LONG_PROVIDER_HOST_PASS|checks="<<checks<<"|events="<<head<<"|reopens=10|guest_atto=0\n";
  }catch(...){std::filesystem::remove_all(dir);throw;}
  std::filesystem::remove_all(dir);
}
