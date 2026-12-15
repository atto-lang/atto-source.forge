// Trusted native storage integration; no guest execution.
#include "runtime/durable_command_inbox_v1.hpp"
#include <cstdlib>
#include <filesystem>
#include <future>
#include <iostream>
#include <stdexcept>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#include <poll.h>
#include <cerrno>
using namespace oresforge::runtime::durable;
using S=SqliteCommandInbox::TimerStatus;
static unsigned checks=0;
static void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);++checks;}
template<class F>static bool rejects(F f){try{f();return false;}catch(const std::exception&){return true;}}
static std::vector<std::uint8_t> b(const std::string& s){return {s.begin(),s.end()};}
int main(){
  char name[]="/tmp/forge-activation-XXXXXX";const char* dir=mkdtemp(name);
  if(!dir)throw std::runtime_error("mkdtemp");
  const std::string path=std::string(dir)+"/generations.sqlite";
  const Identity a{"tenant","actor","main"},side{"tenant","actor","other"},other{"other","actor","main"};
  try{
    {
      SqliteCommandInbox s(path),t(path);
      s.grant_epoch(a.tenant,a.actor,1);s.grant_epoch(other.tenant,other.actor,1);
      require(s.schedule_timer(a,1,"one",0,b("payload"))==S::Scheduled,"legacy setup");
      require(s.commit_command(a,1,"legacy",0,b("cmd"),{{1,b("legacy")}},b("ok")).last_version==1,"legacy command");
      auto pre=s.inspect_activation(a,1);
      require(pre.generation==0&&!pre.active,"not enrolled");
      auto start=[&](SqliteCommandInbox& store){try{return store.begin_activation(a,1,0).generation;}catch(const std::runtime_error&){return std::uint64_t{0};}};
      auto x=std::async(std::launch::async,[&]{return start(s);});
      auto y=std::async(std::launch::async,[&]{return start(t);});
      require(x.get()+y.get()==1,"exactly one activation CAS");
      require(s.inspect_activation(side,1).active&&s.inspect_activation(side,1).generation==1,"actor-wide slot authority");
      require(rejects([&]{s.begin_activation(a,1,1);}),"active conflict");
      require(rejects([&]{s.resolve(a,1,"legacy",b("cmd"));}),"legacy replay denied");
      require(rejects([&]{s.commit_command(a,1,"new",1,b("cmd"),{{1,b("new")}},{});}),"legacy commit denied");
      require(rejects([&]{s.schedule_timer(side,1,"two",0,{});}),"legacy schedule denied across slots");
      require(rejects([&]{s.enqueue_timer(a,1,"one",0);}),"legacy enqueue denied");
      require(rejects([&]{s.cancel_timer(a,1,"one");}),"legacy cancel denied");
      require(rejects([&]{s.list_timers(a,1);}),"legacy list denied");
      require(rejects([&]{s.pump_due_timers(a,1,0);}),"legacy pump denied");
      require(rejects([&]{s.consume_timer(a,1,"one",1,{{1,b("timer")}},{});}),"legacy consume denied");
      require(s.resolve(a,1,"legacy",b("cmd"),1)->duplicate,"new generation can reconcile legacy receipt");
      require(s.schedule_timer(other,1,"one",0,{})==S::Scheduled,"other tenant unaffected");
      require(s.pump_due_timers(a,1,0,1).newly_queued==1,"first generation pump");
      s.retire_activation(a,1,1);t.retire_activation(a,1,1);
      require(!s.inspect_activation(a,1).active,"retirement persistent");
      require(rejects([&]{s.consume_timer(a,1,"one",1,{{1,b("timer")}},b("reply"),1);}),"retired commit denied");
      require(rejects([&]{s.list_timers(a,1);}),"retired legacy denied");
    }
    {
      SqliteCommandInbox s(path),t(path);
      auto g=s.begin_activation(side,1,1);
      require(g.active&&g.epoch==1&&g.generation==2,"same epoch replacement");
      require(rejects([&]{t.retire_activation(a,1,1);}),"old retirement denied");
      require(rejects([&]{t.pump_due_timers(a,1,0,1);}),"old pump denied");
      require(rejects([&]{t.resolve(a,1,"legacy",b("cmd"),1);}),"old read denied");
      require(rejects([&]{t.commit_command(a,1,"new",1,b("cmd"),{{1,b("new")}},b("reply"),1);}),"old command denied");
      require(rejects([&]{t.consume_timer(a,1,"one",1,{{1,b("timer")}},b("reply"),1);}),"old timer completion denied");
      require(s.pump_due_timers(a,1,0,2).queued.size()==1,"queued recovery");
      auto r=s.consume_timer(a,1,"one",1,{{1,b("timer")}},b("reply"),2);
      require(!r.duplicate&&r.last_version==2,"replacement commit");
      s.grant_epoch(a.tenant,a.actor,1);
      require(s.inspect_activation(a,1).active,"same epoch grant preserves generation");
      s.grant_epoch(a.tenant,a.actor,2);
      require(!s.inspect_activation(a,2).active,"placement change retires authority");
      require(rejects([&]{t.list_timers(a,1,2);}),"old epoch denied");
      require(rejects([&]{t.list_timers(a,2,2);}),"old generation cannot attach new epoch");
      require(rejects([&]{t.list_timers(a,2);}),"no legacy downgrade after migration");
      require(s.begin_activation(a,2,2).generation==3,"generation monotonic across epochs");
      auto replay=s.consume_timer(a,2,"one",1,{{1,b("different")}},b("bad"),3);
      require(replay.duplicate&&replay.reply==b("reply")&&replay.last_version==2,"original durable receipt across replacement");
      require(s.commit_command(a,2,"new",2,b("cmd"),{{1,b("new")}},b("ok"),3).last_version==3,"command commit with current generation");
    }
    {
      SqliteCommandInbox s(path);
      require(s.inspect_activation(a,2).generation==3&&s.inspect_activation(a,2).active,"reopen retains active lease");
      require(rejects([&]{s.begin_activation(a,2,3);}),"reopen cannot silently replace live lease");
      s.retire_activation(a,2,3);
      require(s.begin_activation(a,2,3).generation==4,"supervisor explicit recovery");
    }
    // Actual process death after durable activation commit but before reply.
    {SqliteCommandInbox s(path);s.retire_activation(a,2,4);}
    int pipes[2];if(pipe(pipes)!=0)throw std::runtime_error("pipe");
    const auto pid=fork();
    if(pid<0){close(pipes[0]);close(pipes[1]);throw std::runtime_error("fork");}
    if(pid==0){
      close(pipes[0]);
      try{
        SqliteCommandInbox s(path);
        if(s.begin_activation(a,2,4).generation!=5)_exit(91);
        const char ready='C';if(write(pipes[1],&ready,1)!=1)_exit(92);
        for(;;)pause();
      }catch(...){_exit(93);}
    }
    close(pipes[1]);pollfd fd{pipes[0],POLLIN,0};char ready=0;int rc;
    do{rc=poll(&fd,1,10000);}while(rc<0&&errno==EINTR);
    const auto n=rc>0?read(pipes[0],&ready,1):0;close(pipes[0]);
    const int killed=kill(pid,SIGKILL);int status=0;pid_t waited;
    do{waited=waitpid(pid,&status,0);}while(waited<0&&errno==EINTR);
    require(n==1&&ready=='C'&&killed==0&&waited==pid&&WIFSIGNALED(status)&&WTERMSIG(status)==SIGKILL,"process kill after activation commit");
    {
      SqliteCommandInbox s(path);const auto prior=s.inspect_activation(a,2);
      require(prior.active&&prior.generation==5,"lost activation receipt reconciles");
      require(rejects([&]{s.begin_activation(a,2,4);}),"lost receipt cannot reissue");
      require(rejects([&]{s.begin_activation(a,2,5);}),"no implicit takeover");
      require(rejects([&]{s.list_timers(a,2,4);}),"stale before crash denied");
      s.retire_activation(a,2,5);
      require(s.begin_activation(a,2,5).generation==6,"explicit recovery after process death");
    }
    sqlite3* raw=nullptr;
    if(sqlite3_open(path.c_str(),&raw)!=SQLITE_OK){if(raw)sqlite3_close(raw);throw std::runtime_error("audit open");}
    const int changed=sqlite3_exec(raw,"UPDATE durable_activation_generations_v1 SET active=0,generation=9223372036854775807 WHERE tenant='tenant' AND actor='actor'",nullptr,nullptr,nullptr);
    sqlite3_close(raw);
    require(changed==SQLITE_OK,"exhaustion fixture");
    {
      SqliteCommandInbox s(path);
      require(rejects([&]{s.begin_activation(a,2,static_cast<std::uint64_t>(INT64_MAX));}),"generation exhaustion");
      require(!s.inspect_activation(a,2).active,"exhaustion failure atomic");
    }
    std::filesystem::remove_all(dir);
  }catch(...){std::filesystem::remove_all(dir);throw;}
  std::cout<<"FORGE_ACTIVATION_GENERATION_HOST_PASS|checks="<<checks<<"|sigkill=1|guest_atto=0\n";
}
