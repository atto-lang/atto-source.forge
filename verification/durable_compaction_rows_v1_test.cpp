#include "runtime/durable_compaction_rows_v1.hpp"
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
  sqlite3* db=nullptr;
  explicit Db(const std::string& path){if(sqlite3_open(path.c_str(),&db)!=SQLITE_OK){if(db)sqlite3_close(db);throw std::runtime_error("open");}sqlite3_busy_timeout(db,10000);}
  ~Db(){sqlite3_close(db);}
  Db(const Db&)=delete;
  void sql(const char* q){if(sqlite3_exec(db,q,nullptr,nullptr,nullptr)!=SQLITE_OK)throw std::runtime_error(sqlite3_errmsg(db));}
  int count(const char* q){sqlite3_stmt* p=nullptr;if(sqlite3_prepare_v2(db,q,-1,&p,nullptr)!=SQLITE_OK)throw std::runtime_error("prepare");const int rc=sqlite3_step(p);const int n=rc==SQLITE_ROW?sqlite3_column_int(p,0):-1;sqlite3_finalize(p);return n;}
};
static void inventory(Db& d,int rows,int effects,int cursor){
  require(d.count("SELECT count(*) FROM durable_command_inbox WHERE tenant='t' AND actor='a' AND slot='s' AND op LIKE '@seq:p:%'")==rows,"receipt inventory");
  require(d.count("SELECT count(*) FROM durable_producer_turns_v1 WHERE tenant='t' AND actor='a' AND slot='s' AND producer='p'")==rows,"manifest inventory");
  require(d.count("SELECT count(*) FROM durable_outbox_v1 WHERE tenant='t' AND actor='a' AND slot='s' AND first_version IN(1,3)")==effects,"effect inventory");
  require(d.count("SELECT coalesce(max(through),0) FROM durable_producer_compaction_v1 WHERE tenant='t' AND actor='a' AND slot='s' AND producer='p'")==cursor,"cursor inventory");
  require(d.count("SELECT count(*) FROM durable_command_inbox WHERE op='legacy' OR op='@seq:q:1' OR tenant='u'")==3,"unrelated receipts preserved");
  require(d.count("SELECT count(*) FROM durable_events")==4,"journal untouched");
}
static void kill_at(const std::string& path,bool commit){
  int p[2];if(pipe(p)!=0)throw std::runtime_error("pipe");const auto pid=fork();
  if(pid<0){close(p[0]);close(p[1]);throw std::runtime_error("fork");}
  if(pid==0){close(p[0]);try{Db d(path);d.sql("BEGIN IMMEDIATE");CompactionRowsV1 r(d.db,"t","a","s");r.erase_turn("p",1,1,2);r.advance("p",0,1);if(commit)d.sql("COMMIT");const char ready='C';if(write(p[1],&ready,1)!=1)_exit(91);for(;;)pause();}catch(...){_exit(92);}}
  close(p[1]);pollfd fd{p[0],POLLIN,0};char ready=0;int rc;do{rc=poll(&fd,1,10000);}while(rc<0&&errno==EINTR);
  const auto n=rc>0?read(p[0],&ready,1):0;close(p[0]);const int killed=kill(pid,SIGKILL);int status=0;pid_t waited;do{waited=waitpid(pid,&status,0);}while(waited<0&&errno==EINTR);
  require(n==1&&ready=='C'&&killed==0&&waited==pid&&WIFSIGNALED(status)&&WTERMSIG(status)==SIGKILL,"actual process kill");
}
int main(){
  for(std::uint64_t a=0;a<=12;++a)for(std::uint64_t s=0;s<=13;++s)for(std::uint64_t c=0;c<=13;++c)for(std::uint64_t e=0;e<=13;++e)for(std::uint64_t t=0;t<=13;++t){
    const bool want=s<=a&&c<=s&&e<=t&&t<=s&&(t==c||(e==c&&t>c));
    require(compaction_fits_v1(a,s,c,e,t)==want,"bounded cursor arithmetic");
  }
  require(compaction_fits_v1(INT64_MAX,INT64_MAX,INT64_MAX-32,INT64_MAX-32,INT64_MAX),"max boundary");
  require(!compaction_fits_v1(INT64_MAX,INT64_MAX,INT64_MAX-33,INT64_MAX-33,INT64_MAX),"batch bound");
  char name[]="/tmp/forge-compaction-XXXXXX";const char* dir=mkdtemp(name);if(!dir)throw std::runtime_error("mkdtemp");const std::string path=std::string(dir)+"/rows.sqlite";
  try{
    {Db d(path);d.sql("PRAGMA journal_mode=WAL; PRAGMA synchronous=FULL; CREATE TABLE durable_command_inbox(tenant TEXT,actor TEXT,slot TEXT,op TEXT,PRIMARY KEY(tenant,actor,slot,op)); CREATE TABLE durable_outbox_v1(tenant TEXT,actor TEXT,slot TEXT,first_version INTEGER,ordinal INTEGER,ack BLOB,PRIMARY KEY(tenant,actor,slot,first_version,ordinal)); CREATE TABLE durable_producer_turns_v1(tenant TEXT,actor TEXT,slot TEXT,producer TEXT,sequence INTEGER,PRIMARY KEY(tenant,actor,slot,producer,sequence)); CREATE TABLE durable_producer_compaction_v1(tenant TEXT,actor TEXT,slot TEXT,producer TEXT,through INTEGER,PRIMARY KEY(tenant,actor,slot,producer)); CREATE TABLE durable_events(v INTEGER); INSERT INTO durable_events VALUES(1),(2),(3),(4); INSERT INTO durable_command_inbox VALUES('t','a','s','@seq:p:1'),('t','a','s','@seq:p:2'),('t','a','s','@seq:q:1'),('t','a','s','legacy'),('u','a','s','@seq:p:1'); INSERT INTO durable_producer_turns_v1 VALUES('t','a','s','p',1),('t','a','s','p',2),('t','a','s','q',1),('u','a','s','p',1); INSERT INTO durable_outbox_v1 VALUES('t','a','s',1,0,X'01'),('t','a','s',1,1,X'02'),('t','a','s',3,0,X'03'),('u','a','s',1,0,X'01')");
      require(rejects([&]{CompactionRowsV1 r(d.db,"t","a","s");}),"autocommit denied");
      d.sql("BEGIN");require(rejects([&]{CompactionRowsV1 r(d.db,"t","a","s");}),"deferred transaction denied");d.sql("ROLLBACK");
      d.sql("BEGIN IMMEDIATE");CompactionRowsV1 r(d.db,"t","a","s");require(rejects([&]{r.erase_turn("p",1,1,3);}),"effect count mismatch");d.sql("ROLLBACK");inventory(d,2,3,0);
      d.sql("CREATE TRIGGER fail_manifest BEFORE DELETE ON durable_producer_turns_v1 BEGIN SELECT RAISE(ABORT,'injected'); END; BEGIN IMMEDIATE");
      require(rejects([&]{r.erase_turn("p",1,1,2);}),"late deletion failure");d.sql("ROLLBACK; DROP TRIGGER fail_manifest");inventory(d,2,3,0);
      d.sql("BEGIN IMMEDIATE");require(rejects([&]{r.advance("p",1,2);}),"missing noninitial cursor");d.sql("ROLLBACK");
    }
    kill_at(path,false);{Db d(path);inventory(d,2,3,0);}
    kill_at(path,true);{Db d(path);inventory(d,1,1,1);}
    auto attempt=[&](){Db d(path);d.sql("BEGIN IMMEDIATE");CompactionRowsV1 r(d.db,"t","a","s");try{r.erase_turn("p",2,3,1);r.advance("p",1,2);d.sql("COMMIT");return 1;}catch(const std::runtime_error&){d.sql("ROLLBACK");return 0;}};
    auto a=std::async(std::launch::async,attempt);auto b=std::async(std::launch::async,attempt);require(a.get()+b.get()==1,"concurrent deletion commits once");
    {Db d(path);inventory(d,0,0,2);d.sql("BEGIN IMMEDIATE");CompactionRowsV1 r(d.db,"t","a","s");require(rejects([&]{r.advance("p",1,3);}),"stale cursor denied");d.sql("ROLLBACK");inventory(d,0,0,2);}
  }catch(...){std::filesystem::remove_all(dir);throw;}
  std::filesystem::remove_all(dir);std::cout<<"FORGE_COMPACTION_ROWS_HOST_PASS|checks="<<checks<<"|sigkill=2|guest_atto=0\n";
}
