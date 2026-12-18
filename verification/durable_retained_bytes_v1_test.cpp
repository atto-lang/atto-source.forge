// Full provider retained-byte admission and reclamation regression.
#include "runtime/durable_command_inbox_v1.hpp"
#include <cstdlib>
#include <filesystem>
#include <iostream>
using namespace oresforge::runtime::durable;
using A=ProducerAdmissionV1;
static unsigned checks=0;
static void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);++checks;}
int main(){
  char name[]="/tmp/forge-retained-bytes-XXXXXX";const char* dir=mkdtemp(name);if(!dir)throw std::runtime_error("mkdtemp");
  const std::string path=std::string(dir)+"/provider.sqlite";
  const Identity id{"t","a","main"},other{"t","b","main"};
  std::vector<Event> events(16,Event{1,std::vector<std::uint8_t>(65536,7)});
  events.back().bytes.resize(65536-132); // exactly 1 MiB encoded batch
  const std::vector<Event> small{{1,{9}}};
  try{
    {
      SqliteCommandInbox s(path);s.grant_epoch("t","a",1);s.begin_activation(id,1,0);s.register_producer(id,1,1,"line","p");
      for(unsigned i=1;i<=64;++i){auto r=s.commit_producer_command(id,1,1,"line","p",i,16*(i-1),{},events,{});require(r.status==A::Committed&&r.receipt&&r.receipt->last_version==16*i,"fill command byte cap");}
      bool rejected=false;try{s.commit_producer_command(id,1,1,"line","p",65,1024,{},small,{});}catch(const std::runtime_error& e){rejected=std::string(e.what())=="ACTOR_RETAINED_BYTES_FULL";}
      require(rejected,"reject new bytes");
      require(s.inspect_producer_command(id,1,1,"line","p",65,{}).status==A::Next,"sequence rollback");
      require(s.commit_producer_command(id,1,1,"line","p",64,1008,{},small,{}).status==A::Duplicate,"duplicate at cap");
      s.grant_epoch("t","b",1);s.begin_activation(other,1,0);
      require(s.commit_command(other,1,"foreign",0,{},small,{},1).last_version==1,"other actor headroom");
      require(s.save_snapshot(id,1,1,"line",1024,1,{4}).version==1024,"independent snapshot budget and head rollback");
      s.enable_incremental_journal(id,1,1,"line");
      require(s.settle_producer(id,1,1,"line","p",0,1).settled==1,"settle");
      require(s.compact_producer_receipts(id,1,1,"line","p",0,1).commands==1,"receipt reclamation");
      require(s.truncate_journal(id,1,1,"line",0,16).version==16,"journal reclamation");
      require(s.commit_producer_command(id,1,1,"line","p",65,1024,{},small,{}).status==A::Committed,"reclaimed bytes admit new work");
    }
    {SqliteCommandInbox s(path);require(s.inspect_producer_command(id,1,1,"line","p",1,{}).status==A::Expired,"expired after reopen");require(s.inspect_producer_command(id,1,1,"line","p",65,{}).status==A::Duplicate,"new receipt after reopen");}
  }catch(...){std::filesystem::remove_all(dir);throw;}
  std::filesystem::remove_all(dir);std::cout<<"FORGE_RETAINED_BYTES_HOST_PASS|checks="<<checks<<"|guest_atto=0\n";
}
