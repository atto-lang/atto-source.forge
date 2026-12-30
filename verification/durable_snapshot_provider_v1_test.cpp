// Trusted native provider fixture, no reducer or guest proof.
#include "runtime/durable_command_inbox_v1.hpp"
#include <cstdlib>
#include <unistd.h> // mkdtemp on macOS
#include <filesystem>
#include <iostream>
using namespace oresforge::runtime::durable;
static unsigned checks=0;
static void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);++checks;}
template<class F>static bool rejects(F f){try{f();return false;}catch(const std::exception&){return true;}}
static void raw(const std::string& path,const char* query){
  sqlite3* db=nullptr;
  if(sqlite3_open(path.c_str(),&db)!=SQLITE_OK){if(db)sqlite3_close(db);throw std::runtime_error("raw open");}
  const auto rc=sqlite3_exec(db,query,nullptr,nullptr,nullptr);sqlite3_close(db);
  if(rc!=SQLITE_OK)throw std::runtime_error("raw query");
}
int main(){
  char name[]="/tmp/forge-snapshot-XXXXXX";const char* dir=mkdtemp(name);
  if(!dir)throw std::runtime_error("mkdtemp");
  const std::string path=std::string(dir)+"/snapshot.sqlite";
  const Identity id{"tenant","actor","main"},side{"tenant","actor","side"},other{"other","actor","main"};
  const std::vector<Event> events{{1,{7}}};
  const std::vector<std::uint8_t> state{1,2,3};
  SnapshotDigestV1 first{};
  try{
    {
      SqliteCommandInbox s(path);
      s.grant_epoch(id.tenant,id.actor,1);
      require(rejects([&]{s.save_snapshot(id,1,0,"line",1,1,state);}),"legacy rejected");
      require(s.begin_activation(id,1,0).generation==1,"activate");
      require(!s.load_snapshot(id,1,1,"line"),"missing");
      require(rejects([&]{s.save_snapshot(id,1,1,"line",1,1,state);}),"no head");
      require(s.commit_command(id,1,"one",0,{},events,{},1).last_version==1,"first event");
      auto saved=s.save_snapshot(id,1,1,"line",1,1,state);
      first=saved.digest;
      require(saved.state==state&&saved.version==1&&saved.schema==1,"saved state");
      require(s.save_snapshot(id,1,1,"line",1,1,state).digest==first,"idempotent save");
      require(rejects([&]{s.save_snapshot(id,1,1,"line",1,1,{9});}),"same version different state");
      require(rejects([&]{s.save_snapshot(id,1,1,"line",1,2,state);}),"same version different schema");
      require(rejects([&]{s.load_snapshot(id,1,1,"other-line");}),"timeline conflict");
      require(!s.load_snapshot(side,1,1,"line"),"slot isolation");
      s.grant_epoch(other.tenant,other.actor,1);s.begin_activation(other,1,0);
      require(!s.load_snapshot(other,1,1,"line"),"tenant isolation");
      require(s.commit_command(id,1,"two",1,{},events,{},1).last_version==2,"second event");
      require(s.load_snapshot(id,1,1,"line")->version==1,"old snapshot is prefix");
      require(s.save_snapshot(id,1,1,"line",1,1,state).digest==first,"lost save receipt after head advance");
      require(rejects([&]{s.save_snapshot(id,1,1,"line",3,1,state);}),"future snapshot denied");
    }
    raw(path,"CREATE TRIGGER snapshot_fault BEFORE UPDATE ON durable_snapshots_v1 BEGIN SELECT RAISE(ABORT,'injected'); END");
    {
      SqliteCommandInbox s(path);
      require(rejects([&]{s.save_snapshot(id,1,1,"line",2,2,{4});}),"failed replacement");
      require(s.load_snapshot(id,1,1,"line")->digest==first,"previous snapshot preserved");
    }
    raw(path,"DROP TRIGGER snapshot_fault");
    {
      SqliteCommandInbox s(path);
      require(s.save_snapshot(id,1,1,"line",2,2,{4}).version==2,"advance snapshot");
      require(rejects([&]{s.save_snapshot(id,1,1,"line",1,1,state);}),"regression denied");
      s.retire_activation(id,1,1);require(s.begin_activation(id,1,1).generation==2,"replacement");
      require(rejects([&]{s.load_snapshot(id,1,1,"line");}),"stale load");
      require(rejects([&]{s.save_snapshot(id,1,1,"line",2,2,{4});}),"stale save");
      require(s.load_snapshot(id,1,2,"line")->state==std::vector<std::uint8_t>{4},"replacement recovery");
      require(s.resolve(id,1,"one",{},2)->last_version==1,"old command still replayable");
    }
    raw(path,"UPDATE durable_snapshots_v1 SET state=X'05'");
    {
      SqliteCommandInbox s(path);
      require(rejects([&]{s.load_snapshot(id,1,2,"line");}),"state corruption");
      require(rejects([&]{s.save_snapshot(id,1,2,"line",2,2,{4});}),"cannot overwrite corruption");
    }
    raw(path,"UPDATE durable_snapshots_v1 SET state=X'04'; UPDATE durable_events SET payload=X'09' WHERE tenant='tenant' AND actor='actor' AND slot='main' AND version=1");
    {
      SqliteCommandInbox s(path);
      require(rejects([&]{s.load_snapshot(id,1,2,"line");}),"journal corruption");
    }
    raw(path,"UPDATE durable_events SET payload=X'07' WHERE tenant='tenant' AND actor='actor' AND slot='main' AND version=1");
    {
      SqliteCommandInbox s(path);
      require(s.load_snapshot(id,1,2,"line")->version==2,"reopen verified");
    }
    std::cout<<"FORGE_SNAPSHOT_PROVIDER_HOST_PASS|checks="<<checks<<"|guest_atto=0\n";
  }catch(...){std::filesystem::remove_all(dir);throw;}
  std::filesystem::remove_all(dir);
}
