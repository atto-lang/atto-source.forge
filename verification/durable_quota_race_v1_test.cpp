// Complete provider: two SQLite connections race at the actor-wide quota.
#include "runtime/durable_command_inbox_v1.hpp"
#include <barrier>
#include <cstdlib>
#include <filesystem>
#include <future>
#include <iostream>
using namespace oresforge::runtime::durable;
using S=SqliteCommandInbox::TimerStatus;
static unsigned checks=0;
static void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);++checks;}
int main(){
  char name[]="/tmp/forge-quota-race-XXXXXX";const char* dir=mkdtemp(name);if(!dir)throw std::runtime_error("mkdtemp");
  const std::string path=std::string(dir)+"/provider.sqlite";
  const Identity left{"t","a","left"},right{"t","a","right"};
  const std::vector<Event> event{{1,{7}}};
  const std::vector<OutboxEffect> effects(16,{"sink",{}});
  try{
    {
      SqliteCommandInbox s(path),t(path);s.grant_epoch("t","a",1);s.begin_activation(left,1,0);
      for(unsigned j=0;j<4;++j){
        const Identity id{"t","a","s"+std::to_string(j)};
        for(unsigned i=0;i<255;++i)require(s.schedule_timer(id,1,"timer"+std::to_string(i),100,{},1)==S::Scheduled,"fill timer rows");
        for(unsigned i=0;i<(j==3?15u:16u);++i)require(s.commit_command(id,1,"op"+std::to_string(i),i,{},event,{},1,effects).last_version==i+1,"fill outbox rows");
      }
      std::barrier start(2);
      auto compete=[&](SqliteCommandInbox& db,const Identity& id){
        start.arrive_and_wait();
        unsigned admitted=0,denied=0;
        for(unsigned i=0;i<4;++i){auto status=db.schedule_timer(id,1,"timer"+std::to_string(i),100,{},1);if(status==S::Scheduled)++admitted;else if(status==S::Full)++denied;else throw std::runtime_error("unexpected timer status");}
        start.arrive_and_wait();
        bool committed=false;
        try{auto r=db.commit_command(id,1,"race",0,{},event,{},1,effects);if(r.last_version!=1||r.duplicate)throw std::logic_error("unexpected receipt");committed=true;}
        catch(const std::runtime_error& e){if(std::string(e.what())!="ACTOR_RETAINED_QUOTA_FULL")throw;}
        return std::tuple{admitted,denied,committed};
      };
      auto a=std::async(std::launch::async,[&]{return compete(s,left);});
      auto b=std::async(std::launch::async,[&]{return compete(t,right);});
      const auto [al,dl,cl]=a.get();const auto [ar,dr,cr]=b.get();
      require(al+ar==4&&dl+dr==4,"exactly remaining four timer rows");
      require(cl!=cr,"exactly one outbox transaction admitted");
      require(s.list_timers(left,1,1).size()+s.list_timers(right,1,1).size()==4,"timer inventory");
      require(s.pending_outbox(left,1,1,16).size()+s.pending_outbox(right,1,1,16).size()==16,"outbox inventory");
      const auto& loser=cl?right:left;const auto& winner=cl?left:right;
      require(!s.resolve(loser,1,"race",{},1),"failed transaction leaves no receipt");
      auto before=s.load_recovery_bundle(loser,1,1,"line");
      require(before.head==0&&before.tail.empty()&&!before.snapshot,"failed transaction leaves no events or head");
      require(s.commit_command(loser,1,"noeffect",0,{},event,{},1).last_version==1,"failed transaction leaves slot usable");
      require(s.commit_command(winner,1,"race",0,{},event,{},1,effects).duplicate,"winner receipt retained at cap");
    }
    {
      SqliteCommandInbox s(path);const Identity extra{"t","a","extra"};
      require(s.schedule_timer(extra,1,"new",100,{},1)==S::Full,"reopen timer cap");
      require(s.list_timers(left,1,1).size()+s.list_timers(right,1,1).size()==4,"reopen timer inventory");
      require(s.pending_outbox(left,1,1,16).size()+s.pending_outbox(right,1,1,16).size()==16,"reopen outbox inventory");
    }
    std::cout<<"FORGE_QUOTA_RACE_HOST_PASS|checks="<<checks<<"|guest_atto=0\n";
  }catch(...){std::filesystem::remove_all(dir);throw;}
  std::filesystem::remove_all(dir);
}
