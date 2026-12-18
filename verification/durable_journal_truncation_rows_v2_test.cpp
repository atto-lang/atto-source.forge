#include "runtime/durable_journal_truncation_rows_v2.hpp"
#include <cstdlib>
#include <filesystem>
#include <future>
#include <iostream>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#include <poll.h>
#include <cerrno>
using namespace oresforge::runtime::durable;
static unsigned checks=0;
static void require(bool ok,const char* why){if(!ok)throw std::runtime_error(why);++checks;}
template<class F>static bool rejects(F f){try{f();return false;}catch(const std::exception&){return true;}}
struct Db{
  sqlite3* p=nullptr;
  explicit Db(const std::string& path){if(sqlite3_open(path.c_str(),&p)!=SQLITE_OK){if(p)sqlite3_close(p);throw std::runtime_error("open");}sqlite3_busy_timeout(p,10000);}
  ~Db(){sqlite3_close(p);}
  Db(const Db&)=delete;
  void sql(const char* q){if(sqlite3_exec(p,q,nullptr,nullptr,nullptr)!=SQLITE_OK)throw std::runtime_error(sqlite3_errmsg(p));}
  int count(const char* q){sqlite3_stmt* st=nullptr;if(sqlite3_prepare_v2(p,q,-1,&st,nullptr)!=SQLITE_OK)throw std::runtime_error("prepare");const int rc=sqlite3_step(st);const auto v=rc==SQLITE_ROW?sqlite3_column_int(st,0):-1;sqlite3_finalize(st);return v;}
};
static JournalBaseV2 genesis(){return {0,journal_genesis_v2("t","a","s","line")};}
static void cut(Db& d,JournalBaseV2 base,std::uint64_t through){
  JournalBaseV2 next{through,journal_extend_v2(d.p,"t","a","s","line",base,through)};
  journal_truncate_rows_v2(d.p,"t","a","s","line",base.version,next);
}
static JournalBaseV2 load(Db& d){
  sqlite3_stmt* st=nullptr;if(sqlite3_prepare_v2(d.p,"SELECT version,anchor,digest FROM durable_journal_base_v2 WHERE tenant='t' AND actor='a' AND slot='s'",-1,&st,nullptr)!=SQLITE_OK)throw std::runtime_error("prepare");
  std::unique_ptr<sqlite3_stmt,decltype(&sqlite3_finalize)> guard(st,sqlite3_finalize);
  if(sqlite3_step(st)!=SQLITE_ROW||sqlite3_column_bytes(st,1)!=32||sqlite3_column_bytes(st,2)!=32)throw std::runtime_error("base row");
  JournalBaseV2 base{static_cast<std::uint64_t>(sqlite3_column_int64(st,0)),{}};
  const auto* a=static_cast<const std::uint8_t*>(sqlite3_column_blob(st,1));const auto* h=static_cast<const std::uint8_t*>(sqlite3_column_blob(st,2));
  for(unsigned i=0;i<32;++i)base.anchor[i]=a[i];
  const auto digest=journal_base_digest_v2("t","a","s","line",base);
  for(unsigned i=0;i<32;++i)if(digest[i]!=h[i])throw std::runtime_error("base digest");
  return base;
}
static void kill_at(const std::string& path,bool commit){
  int pipes[2];if(pipe(pipes)!=0)throw std::runtime_error("pipe");const auto pid=fork();
  if(pid<0){close(pipes[0]);close(pipes[1]);throw std::runtime_error("fork");}
  if(pid==0){close(pipes[0]);try{Db d(path);d.sql("BEGIN IMMEDIATE");cut(d,load(d),2);if(commit)d.sql("COMMIT");const char ready='C';if(write(pipes[1],&ready,1)!=1)_exit(91);for(;;)pause();}catch(...){_exit(92);}}
  close(pipes[1]);pollfd fd{pipes[0],POLLIN,0};char ready=0;int rc;do{rc=poll(&fd,1,10000);}while(rc<0&&errno==EINTR);
  const auto n=rc>0?read(pipes[0],&ready,1):0;close(pipes[0]);const int killed=kill(pid,SIGKILL);int status=0;pid_t waited;do{waited=waitpid(pid,&status,0);}while(waited<0&&errno==EINTR);
  require(n==1&&ready=='C'&&killed==0&&waited==pid&&WIFSIGNALED(status)&&WTERMSIG(status)==SIGKILL,"actual process kill");
}
int main(){
  char name[]="/tmp/forge-journal-cut-XXXXXX";const char* dir=mkdtemp(name);if(!dir)throw std::runtime_error("mkdtemp");const std::string path=std::string(dir)+"/rows.sqlite";
  SnapshotDigestV1 whole{};
  try{
    {Db d(path);d.sql("PRAGMA journal_mode=WAL; PRAGMA synchronous=FULL; CREATE TABLE durable_events(tenant TEXT,actor TEXT,slot TEXT,version INTEGER,schema INTEGER,payload BLOB,PRIMARY KEY(tenant,actor,slot,version)); CREATE TABLE durable_journal_base_v2(tenant TEXT,actor TEXT,slot TEXT,timeline TEXT,version INTEGER,anchor BLOB,digest BLOB,PRIMARY KEY(tenant,actor,slot)); INSERT INTO durable_events VALUES('t','a','s',1,1,X'01'),('t','a','s',2,1,X'02'),('t','a','s',3,1,X'03'),('u','a','s',1,1,X'ff')");
      const auto b=genesis();const auto digest=journal_base_digest_v2("t","a","s","line",b);
      sqlite3_stmt* st=nullptr;if(sqlite3_prepare_v2(d.p,"INSERT INTO durable_journal_base_v2 VALUES('t','a','s','line',0,?,?)",-1,&st,nullptr)!=SQLITE_OK)throw std::runtime_error("prepare");
      sqlite3_bind_blob(st,1,b.anchor.data(),32,SQLITE_TRANSIENT);sqlite3_bind_blob(st,2,digest.data(),32,SQLITE_TRANSIENT);const auto rc=sqlite3_step(st);sqlite3_finalize(st);require(rc==SQLITE_DONE,"initial base");
      require(rejects([&]{journal_truncate_rows_v2(d.p,"t","a","s","line",0,{1,{}});}),"autocommit rejected");
      d.sql("BEGIN IMMEDIATE");whole=journal_extend_v2(d.p,"t","a","s","line",b,3);d.sql("COMMIT");
      d.sql("CREATE TRIGGER fault BEFORE UPDATE ON durable_journal_base_v2 BEGIN SELECT RAISE(ABORT,'injected'); END; BEGIN IMMEDIATE");
      require(rejects([&]{cut(d,b,2);}),"late fault");d.sql("ROLLBACK; DROP TRIGGER fault");
      require(d.count("SELECT count(*) FROM durable_events")==4&&load(d).version==0,"fault rollback");
    }
    kill_at(path,false);{Db d(path);require(load(d).version==0&&d.count("SELECT count(*) FROM durable_events")==4,"precommit kill rollback");}
    kill_at(path,true);{Db d(path);d.sql("BEGIN IMMEDIATE");const auto b=load(d);require(b.version==2&&d.count("SELECT count(*) FROM durable_events")==2,"postcommit kill durable");require(journal_extend_v2(d.p,"t","a","s","line",b,3)==whole,"recovered chain");d.sql("COMMIT");}
    auto attempt=[&](){Db d(path);d.sql("BEGIN IMMEDIATE");const auto b=load(d);if(b.version==3){d.sql("ROLLBACK");return 0;}cut(d,b,3);d.sql("COMMIT");return 1;};
    auto a=std::async(std::launch::async,attempt);auto b=std::async(std::launch::async,attempt);require(a.get()+b.get()==1,"one concurrent advance");
    {Db d(path);const auto base=load(d);require(base.version==3&&base.anchor==whole,"complete anchor persists");require(d.count("SELECT count(*) FROM durable_events")==1,"foreign tenant preserved");}
  }catch(...){std::filesystem::remove_all(dir);throw;}
  std::filesystem::remove_all(dir);std::cout<<"FORGE_JOURNAL_TRUNCATION_ROWS_HOST_PASS|checks="<<checks<<"|sigkill=2|guest_atto=0\n";
}
