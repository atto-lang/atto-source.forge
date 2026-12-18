// Full provider: reserved acknowledgement and snapshot migration capacity.
#include "runtime/durable_command_inbox_v1.hpp"
#include <cstdlib>
#include <filesystem>
#include <iostream>
using namespace oresforge::runtime::durable;
static unsigned checks=0;
static void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);++checks;}
template<class F>static bool full(F f){try{f();return false;}catch(const std::runtime_error& e){return std::string(e.what())=="ACTOR_RETAINED_BYTES_FULL";}}
int main(){
  char name[]="/tmp/forge-byte-reservations-XXXXXX";const char* dir=mkdtemp(name);if(!dir)throw std::runtime_error("mkdtemp");
  const std::string path=std::string(dir)+"/provider.sqlite";
  const Identity extra{"t","a","extra"},s0{"t","b","s0"},s31{"t","b","s31"};
  const std::vector<Event> events{{1,{7}}};
  const OutboxEffect large{"sink",std::vector<std::uint8_t>(65536,1)};
  const std::vector<std::uint8_t> state(1048576,2),ack(4096,3);
  try{
    {
      SqliteCommandInbox s(path);s.grant_epoch("t","a",1);s.begin_activation(extra,1,0);
      for(unsigned j=0;j<4;++j){const Identity id{"t","a","s"+std::to_string(j)};for(unsigned i=0;i<15;++i)
        require(s.commit_command(id,1,"op"+std::to_string(i),i,{},events,{},1,std::vector<OutboxEffect>(16,large)).last_version==i+1,"fill outbox reserved bytes");}
      require(full([&]{s.commit_command(extra,1,"race",0,{},events,{},1,std::vector<OutboxEffect>(4,large));}),"reserve ack before admitting effect");
      require(!s.resolve(extra,1,"race",{},1),"failed outbox transaction has no receipt");
      require(s.commit_command(extra,1,"race",0,{},events,{},1,std::vector<OutboxEffect>(3,large)).last_version==1,"remaining three effects fit");
      require(full([&]{s.commit_command(extra,1,"more",1,{},events,{},1,{large});}),"remaining bytes insufficient");
      require(s.ack_outbox(extra,1,1,{1,0},ack)==OutboxAck::Recorded,"maximum ack already reserved");
      require(s.ack_outbox(extra,1,1,{1,0},ack)==OutboxAck::Duplicate,"ack retry");
      require(s.pending_outbox(extra,1,1,16).size()==2,"failed turn leaves no effect");
      require(s.save_snapshot(extra,1,1,"line",1,1,state).state==state,"separate snapshot budget");
      s.grant_epoch("t","b",1);s.begin_activation(s0,1,0);
      for(unsigned j=0;j<32;++j){const Identity id{"t","b","s"+std::to_string(j)};
        require(s.commit_command(id,1,"first",0,{},events,{},1).last_version==1,"snapshot fixture head");
        if(j<31)require(s.save_snapshot(id,1,1,"line",1,1,state).state==state,"snapshot charge fits");}
      require(full([&]{s.save_snapshot(s31,1,1,"line",1,1,state);}),"snapshot aggregate byte cap");
      require(!s.load_snapshot(s31,1,1,"line"),"failed snapshot rollback");
      require(s.enable_incremental_journal(s0,1,1,"line").state==state,"base digest reservation permits migration");
      require(s.commit_command(s0,1,"second",1,{},events,{},1).last_version==2,"advance head");
      require(s.save_snapshot(s0,1,1,"line",2,1,{4}).version==2,"replace with smaller snapshot");
      require(s.save_snapshot(s31,1,1,"line",1,1,state).state==state,"reclaimed snapshot budget");
    }
    {SqliteCommandInbox s(path);require(s.ack_outbox(extra,1,1,{1,0},ack)==OutboxAck::Duplicate,"ack persists");require(s.load_snapshot(s0,1,1,"line")->state==std::vector<std::uint8_t>{4},"v2 snapshot persists");require(s.load_snapshot(s31,1,1,"line")->state==state,"new v1 snapshot persists");}
  }catch(...){std::filesystem::remove_all(dir);throw;}
  std::filesystem::remove_all(dir);std::cout<<"FORGE_BYTE_RESERVATIONS_HOST_PASS|checks="<<checks<<"|guest_atto=0\n";
}
