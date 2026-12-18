// Provider-level aggregate quota and retained replay regression.
#include "runtime/durable_command_inbox_v1.hpp"
#include <cstdlib>
#include <filesystem>
#include <iostream>
using namespace oresforge::runtime::durable;
using S=SqliteCommandInbox::TimerStatus;
static unsigned checks=0;
static void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);++checks;}
template<class F>static bool fails(F f,const char* expected){try{f();return false;}catch(const std::exception& e){return std::string(e.what())==expected;}}
int main(){
  char name[]="/tmp/forge-retention-provider-XXXXXX";const char* dir=mkdtemp(name);
  if(!dir)throw std::runtime_error("mkdtemp");
  const std::string path=std::string(dir)+"/provider.sqlite";
  const Identity first{"t","a","s0"},extra{"t","a","extra"},other{"t","b","s0"};
  const std::vector<Event> event{{1,{7}}};
  const std::vector<OutboxEffect> effects(16,{"sink",{}});
  try{
    {
      SqliteCommandInbox s(path);s.grant_epoch("t","a",1);
      require(s.begin_activation(first,1,0).generation==1,"enrolled");
      for(unsigned slot=0;slot<4;++slot){
        const Identity id{"t","a","s"+std::to_string(slot)};
        for(unsigned i=0;i<256;++i)
          require(s.schedule_timer(id,1,"timer"+std::to_string(i),100,{},1)==S::Scheduled,"fill actor timer quota");
        require(s.cancel_timer(id,1,"timer0",1)==S::Cancelled,"cancel retains record");
        for(unsigned i=0;i<16;++i)
          require(s.commit_command(id,1,"op"+std::to_string(i),i,{},event,{},1,effects).last_version==i+1,"fill actor outbox quota");
        require(s.ack_outbox(id,1,1,{1,0},{9})==OutboxAck::Recorded,"ack retains record");
      }
      require(s.schedule_timer(extra,1,"new",100,{},1)==S::Full,"actor timer quota crosses slots");
      require(s.schedule_timer(first,1,"timer0",100,{},1)==S::Cancelled,"cancelled timer retry retained");
      require(fails([&]{s.commit_command(extra,1,"overflow",0,{},event,{},1,{{"sink",{}}});},"ACTOR_RETAINED_QUOTA_FULL"),"outbox aggregate cap");
      require(!s.resolve(extra,1,"overflow",{},1),"failed effect turn has no receipt");
      require(s.commit_command(first,1,"op0",0,{},event,{},1,effects).duplicate,"duplicate command at cap");
      require(s.ack_outbox(first,1,1,{1,0},{9})==OutboxAck::Duplicate,"duplicate ack at cap");
      require(s.commit_command(extra,1,"noeffect",0,{},event,{},1).last_version==1,"effect free turn after outbox saturation");
      s.grant_epoch("t","b",1);s.begin_activation(other,1,0);
      require(s.schedule_timer(other,1,"new",100,{},1)==S::Scheduled,"other actor timer allowance");
      require(s.commit_command(other,1,"new",0,{},event,{},1,effects).last_version==1,"other actor outbox allowance");
    }
    {
      SqliteCommandInbox s(path);
      require(s.schedule_timer(extra,1,"new",100,{},1)==S::Full,"aggregate quota persists");
      require(s.resolve(extra,1,"noeffect",{},1)->last_version==1,"receipt persists");
      require(s.ack_outbox(first,1,1,{1,0},{9})==OutboxAck::Duplicate,"ack persists");
    }
    std::cout<<"FORGE_RETENTION_PROVIDER_HOST_PASS|checks="<<checks<<"|guest_atto=0\n";
  }catch(...){std::filesystem::remove_all(dir);throw;}
  std::filesystem::remove_all(dir);
}
