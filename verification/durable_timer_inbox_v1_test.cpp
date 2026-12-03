// Native trusted-host SQLite timer regression; not compiled Atto guest evidence.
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
static std::vector<std::uint8_t> bytes(const std::string& s){return {s.begin(),s.end()};}
template<class F>static bool rejects(F f){try{f();return false;}catch(const std::exception&){return true;}}
static const Identity id{"tenant","actor","main"};
static void raw_sql(const std::string& path,const char* sql){
  sqlite3* db=nullptr;
  if(sqlite3_open(path.c_str(),&db)!=SQLITE_OK){if(db)sqlite3_close(db);throw std::runtime_error("raw open");}
  const int rc=sqlite3_exec(db,sql,nullptr,nullptr,nullptr);sqlite3_close(db);
  if(rc!=SQLITE_OK)throw std::runtime_error("raw SQL");
}
template<class F>static void kill_after(const std::string& path,F f){
  int p[2];if(pipe(p)!=0)throw std::runtime_error("pipe");
  pid_t child=fork();
  if(child<0){close(p[0]);close(p[1]);throw std::runtime_error("fork");}
  if(child==0){
    close(p[0]);
    try{SqliteCommandInbox s(path);f(s);const char ready='C';if(write(p[1],&ready,1)!=1)_exit(91);for(;;)pause();}
    catch(...){_exit(92);}
  }
  close(p[1]);
  pollfd fd{p[0],POLLIN,0};char ready=0;
  int rc;do{rc=poll(&fd,1,10000);}while(rc<0&&errno==EINTR);
  ssize_t n=rc>0?read(p[0],&ready,1):0;
  close(p[0]);const int killed=kill(child,SIGKILL);
  int status=0;pid_t waited;do{waited=waitpid(child,&status,0);}while(waited<0&&errno==EINTR);
  require(n==1&&ready=='C'&&killed==0&&waited==child&&WIFSIGNALED(status)&&WTERMSIG(status)==SIGKILL,"child commit/SIGKILL receipt");
}
int main(){
  char name[]="/tmp/forge-timer-XXXXXX";const char* dir=mkdtemp(name);
  if(!dir)throw std::runtime_error("mkdtemp");
  const std::string path=std::string(dir)+"/timer.sqlite";
  try{
    {
      SqliteCommandInbox s(path);s.grant_epoch(id.tenant,id.actor,1);
      require(s.schedule_timer(id,1,"fire",10,bytes("payload"))==S::Scheduled,"create");
      require(s.schedule_timer(id,1,"fire",10,bytes("payload"))==S::Scheduled,"create retry");
      require(rejects([&]{s.schedule_timer(id,1,"fire",11,bytes("payload"));}),"due conflict");
      require(rejects([&]{s.schedule_timer(id,1,"fire",10,bytes("different"));}),"payload conflict");
      require(s.enqueue_timer(id,1,"fire",9)==S::NotDue,"early");
      require(s.schedule_timer(id,1,"cancel",0,{})==S::Scheduled,"cancel setup");
      require(s.cancel_timer(id,1,"cancel")==S::Cancelled,"cancel");
      require(s.enqueue_timer(id,1,"cancel",10)==S::Cancelled,"cancel remains terminal");
      require(s.enqueue_timer(id,1,"missing",10)==S::Missing,"missing");
      require(rejects([&]{s.schedule_timer(id,1,"big",0,std::vector<std::uint8_t>(65537));}),"payload cap");
      const Identity other{"other","actor","main"};
      s.grant_epoch(other.tenant,other.actor,1);
      require(s.list_timers(other,1).empty(),"tenant separation");
      require(s.list_timers(id,1).size()==2,"initial inventory");
    }
    kill_after(path,[&](SqliteCommandInbox& s){
      if(s.enqueue_timer(id,1,"fire",10)!=S::Queued)throw std::runtime_error("enqueue");
    });
    {
      SqliteCommandInbox s(path);s.grant_epoch(id.tenant,id.actor,2);
      require(rejects([&]{s.enqueue_timer(id,1,"fire",10);}),"stale enqueue");
      require(rejects([&]{s.consume_timer(id,1,"fire",0,{{1,bytes("e")}},{});}),"stale consume");
      require(s.enqueue_timer(id,2,"fire",10)==S::Queued,"recover queued");
      require(s.cancel_timer(id,2,"fire")==S::TooLate,"too late");
      require(rejects([&]{s.consume_timer(id,2,"fire",1,{{1,bytes("e")}},{});}),"wrong version");
      require(s.list_timers(id,2).size()==2,"reopen inventory");
    }
    raw_sql(path,"CREATE TRIGGER timer_fault BEFORE INSERT ON durable_events WHEN NEW.version=2 BEGIN SELECT RAISE(ABORT,'fault'); END");
    {
      SqliteCommandInbox s(path);
      require(rejects([&]{s.consume_timer(id,2,"fire",0,{{1,bytes("first")},{1,bytes("second")}},bytes("ok"));}),"injected rollback");
      require(s.enqueue_timer(id,2,"fire",10)==S::Queued,"rollback retains inbox");
    }
    raw_sql(path,"DROP TRIGGER timer_fault");
    kill_after(path,[&](SqliteCommandInbox& s){
      const auto r=s.consume_timer(id,2,"fire",0,{{1,bytes("first")},{1,bytes("second")}},bytes("ok"));
      if(r.duplicate||r.first_version!=1||r.last_version!=2)throw std::runtime_error("consume");
    });
    {
      SqliteCommandInbox s(path);s.grant_epoch(id.tenant,id.actor,3);
      require(rejects([&]{s.consume_timer(id,2,"fire",0,{{1,bytes("x")}},{});}),"stale replay");
      const auto r=s.consume_timer(id,3,"fire",0,{{1,bytes("must not rerun")}},bytes("wrong"));
      require(r.duplicate&&r.first_version==1&&r.last_version==2&&r.reply==bytes("ok"),"lost receipt replay");
      const auto next=s.commit_command(id,3,"normal",2,bytes("cmd"),{{1,bytes("normal")}},bytes("reply"));
      require(next.first_version==3&&next.last_version==3,"shared journal");
      for(int i=0;i<17;++i){
        const auto t="q"+std::to_string(i);
        require(s.schedule_timer(id,3,t,0,{})==S::Scheduled,"queue create");
        require(s.enqueue_timer(id,3,t,0)==(i<16?S::Queued:S::Full),"bounded queue");
      }
      require(s.consume_timer(id,3,"q0",3,{{1,bytes("q0")}},{}).last_version==4,"drain");
      require(s.enqueue_timer(id,3,"q16",0)==S::Queued,"retry full");
      for(int i=0;i<237;++i)require(s.schedule_timer(id,3,"retained"+std::to_string(i),0,{})==S::Scheduled,"retained capacity");
      require(s.list_timers(id,3).size()==256,"bounded inventory");
      require(s.schedule_timer(id,3,"excess",0,{})==S::Full,"retained ID cap");
    }
    raw_sql(path,"DELETE FROM durable_events WHERE tenant='tenant' AND actor='actor' AND slot='main' AND version=2");
    {
      SqliteCommandInbox s(path);
      require(rejects([&]{s.consume_timer(id,3,"fire",0,{{1,bytes("x")}},{});}),"corrupt receipt fails closed");
    }

    const std::string scan_path=std::string(dir)+"/scan.sqlite";
    const Identity a{"a","actor","main"},b{"b","actor","main"},c{"c","actor","main"},d{"d","actor","main"};
    {
      SqliteCommandInbox s(scan_path);
      for(const auto& key:{a,b,c,d})s.grant_epoch(key.tenant,key.actor,1);
      require(s.schedule_timer(a,1,"future",100,{})==S::Scheduled,"future");
      require(s.schedule_timer(b,1,"due",5,bytes("b"))==S::Scheduled,"due");
      require(s.schedule_timer(c,1,"queued",5,bytes("c"))==S::Scheduled,"queued setup");
      require(s.enqueue_timer(c,1,"queued",5)==S::Queued,"queued");
      require(s.schedule_timer(d,1,"cancelled",0,{})==S::Scheduled,"cancel setup");
      require(s.cancel_timer(d,1,"cancelled")==S::Cancelled,"cancelled");
      auto p=s.scan_live_timers(10,std::nullopt,1);
      require(p.ready.empty()&&p.next&&p.next->identity.tenant=="a"&&p.next_due==100&&!p.end,"empty live page progresses");
      p=s.scan_live_timers(10,p.next,1);
      require(p.ready.size()==1&&p.ready[0].cursor.identity.tenant=="b"&&p.ready[0].status==S::Scheduled&&p.next,"due page");
      require(s.list_timers(b,1)[0].status==S::Scheduled,"scan is read only");
      p=s.scan_live_timers(0,p.next,1);
      require(p.ready.size()==1&&p.ready[0].status==S::Queued&&p.next,"queued work survives clock uncertainty");
      require(s.schedule_timer(a,1,"behind",0,{})==S::Scheduled,"insert behind cursor");
      p=s.scan_live_timers(10,p.next,1);
      require(p.end&&!p.next&&p.ready.empty(),"terminal excluded");
      p=s.scan_live_timers(10,std::nullopt,8);
      require(p.end&&p.ready.size()==3&&p.ready[0].cursor.timer=="behind","next sweep discovers insert");
      require(rejects([&]{s.scan_live_timers(10,std::nullopt,0);}),"zero page refused");
      require(rejects([&]{s.scan_live_timers(10,std::nullopt,257);}),"oversize page refused");
      require(rejects([&]{s.scan_live_timers(10,SqliteCommandInbox::TimerCursor{{"","actor","main"},"x"},1);}),"bad cursor");
      require(s.pump_due_timers(a,1,0).newly_queued==1,"pump due");
      auto later=s.pump_due_timers(a,1,0);
      require(later.newly_queued==0&&later.queued.size()==1&&later.next_due==100,"pump retry retains queued");
      require(s.cancel_timer(b,1,"due")==S::Cancelled,"cancel after hint");
      require(s.pump_due_timers(b,1,10).queued.empty(),"hint cannot override cancellation");
    }
    kill_after(scan_path,[&](SqliteCommandInbox& s){
      auto result=s.pump_due_timers(a,1,100);
      if(result.newly_queued!=1||result.queued.size()!=2)throw std::runtime_error("pump commit");
    });
    {
      SqliteCommandInbox s(scan_path);s.grant_epoch(a.tenant,a.actor,2);
      require(rejects([&]{s.pump_due_timers(a,1,100);}),"stale pump");
      auto result=s.pump_due_timers(a,2,0);
      require(result.newly_queued==0&&result.queued.size()==2&&!result.next_due,"lost notification recovered after kill");
      const Identity q{"queue","actor","main"};s.grant_epoch(q.tenant,q.actor,1);
      for(int i=0;i<18;++i)require(s.schedule_timer(q,1,"t"+std::to_string(i),static_cast<unsigned>(i),{})==S::Scheduled,"batch fixture");
      SqliteCommandInbox second(scan_path);
      auto one=std::async(std::launch::async,[&]{return s.pump_due_timers(q,1,18);});
      auto two=std::async(std::launch::async,[&]{return second.pump_due_timers(q,1,18);});
      auto x=one.get(),y=two.get();
      require(x.newly_queued+y.newly_queued==16&&x.queued.size()==16&&y.queued.size()==16,"concurrent connections serialized");
      for(unsigned i=0;i<16;++i)require(x.queued[i].due==i&&y.queued[i].due==i,"ordered batch");
      require(x.next_due==16&&y.next_due==16,"backpressure due remains");
      require(s.consume_timer(q,1,"t0",0,{{1,bytes("e")}},{}).last_version==1,"batch drain");
      auto refill=second.pump_due_timers(q,1,18);
      require(refill.newly_queued==1&&refill.queued.size()==16&&refill.next_due==17,"batch refill");
      second.grant_epoch(q.tenant,q.actor,2);
      require(rejects([&]{s.pump_due_timers(q,1,18);}),"other connection fence");
    }
    const std::string audit_path=std::string(dir)+"/audit.sqlite";
    {
      SqliteCommandInbox s(audit_path);s.grant_epoch(id.tenant,id.actor,1);
      require(s.commit_command(id,1,"op",0,bytes("cmd"),{{1,bytes("e")}},bytes("ok")).last_version==1,"audit command");
      require(s.schedule_timer(id,1,"a",0,{})==S::Scheduled,"audit first");
      require(s.schedule_timer(id,1,"b",0,{})==S::Scheduled,"audit second");
    }
    raw_sql(audit_path,"UPDATE durable_fences SET epoch='1x'");
    {
      SqliteCommandInbox s(audit_path);
      require(rejects([&]{s.pump_due_timers(id,1,0);}),"noninteger epoch");
      require(rejects([&]{s.grant_epoch(id.tenant,id.actor,2);}),"cannot silently repair malformed authority");
    }
    raw_sql(audit_path,"UPDATE durable_fences SET epoch=1; UPDATE durable_head SET version='1x'");
    {
      SqliteCommandInbox s(audit_path);
      require(rejects([&]{s.resolve(id,1,"op",bytes("cmd"));}),"noninteger head");
    }
    raw_sql(audit_path,"UPDATE durable_head SET version=1; UPDATE durable_command_inbox SET request='cmd'");
    {
      SqliteCommandInbox s(audit_path);
      require(rejects([&]{s.resolve(id,1,"op",bytes("cmd"));}),"text is not canonical request blob");
    }
    raw_sql(audit_path,"UPDATE durable_command_inbox SET request=X'636D64'; UPDATE durable_events SET schema='1x'");
    {
      SqliteCommandInbox s(audit_path);
      require(rejects([&]{s.resolve(id,1,"op",bytes("cmd"));}),"noninteger event schema");
    }
    raw_sql(audit_path,"UPDATE durable_events SET schema=1; UPDATE durable_timers_v1 SET first_version=1 WHERE timer='b'");
    {
      SqliteCommandInbox s(audit_path);
      require(rejects([&]{s.enqueue_timer(id,1,"b",0);}),"scheduled partial receipt rejected");
      require(rejects([&]{s.pump_due_timers(id,1,0);}),"batch malformed receipt rollback");
      require(s.list_timers(id,1)[0].status==S::Scheduled,"first timer not partially admitted");
    }
    raw_sql(audit_path,"UPDATE durable_timers_v1 SET first_version=NULL WHERE timer='b'");
    {
      SqliteCommandInbox s(audit_path);
      require(s.pump_due_timers(id,1,0).newly_queued==2,"recovered valid batch");
    }
    raw_sql(audit_path,"UPDATE durable_timers_v1 SET reply=X'78' WHERE timer='b'");
    {
      SqliteCommandInbox s(audit_path);
      require(rejects([&]{s.pump_due_timers(id,1,0);}),"queued partial receipt rejected");
      require(rejects([&]{s.consume_timer(id,1,"b",1,{{1,bytes("x")}},{});}),"malformed queued consume rejected");
    }
    std::filesystem::remove_all(dir);
    std::cout<<"FORGE_TIMER_HOST_PASS|checks="<<checks<<"|sigkill=3|guest_atto=0\n";
  }catch(...){std::filesystem::remove_all(dir);throw;}
}
