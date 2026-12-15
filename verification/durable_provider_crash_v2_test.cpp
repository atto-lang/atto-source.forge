// Complete provider post-commit crash/reconciliation witness. No guest execution.
#include "runtime/durable_command_inbox_v1.hpp"
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <cerrno>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
using namespace oresforge::runtime::durable;
using A=ProducerAdmissionV1;
static unsigned checks=0,kills=0;
static void require(bool b,const char* why){if(!b)throw std::runtime_error(why);++checks;}
template<class F>static void kill_after(const std::string& path,F action){
  int fds[2];if(pipe(fds))throw std::runtime_error("pipe");
  const auto child=fork();if(child<0){close(fds[0]);close(fds[1]);throw std::runtime_error("fork");}
  if(child==0){close(fds[0]);try{SqliteCommandInbox store(path);action(store);const char ready='C';if(write(fds[1],&ready,1)!=1)_exit(91);for(;;)pause();}catch(...){_exit(92);}}
  close(fds[1]);pollfd fd{fds[0],POLLIN,0};int rc;do{rc=poll(&fd,1,10000);}while(rc<0&&errno==EINTR);
  char ready=0;const auto bytes=rc>0?read(fds[0],&ready,1):0;close(fds[0]);
  const auto killed=kill(child,SIGKILL);int status=0;pid_t waited;do{waited=waitpid(child,&status,0);}while(waited<0&&errno==EINTR);
  require(bytes==1&&ready=='C'&&killed==0&&waited==child&&WIFSIGNALED(status)&&WTERMSIG(status)==SIGKILL,"actual postcommit process kill");++kills;
}
int main(){
  char name[]="/tmp/forge-provider-crash-XXXXXX";const char* dir=mkdtemp(name);if(!dir)throw std::runtime_error("mkdtemp");
  const std::string path=std::string(dir)+"/store.sqlite";
  const Identity id{"t","a","s"};const std::vector<Event> events{{1,{7}},{1,{8}}};
  const std::vector<OutboxEffect> effects{{"sink",{9}}};SnapshotDigestV1 digest{};
  try{
    {SqliteCommandInbox s(path);s.grant_epoch("t","a",1);s.register_producer(id,1,s.begin_activation(id,1,0).generation,"line","p");}
    kill_after(path,[&](auto& s){if(s.commit_producer_command(id,1,1,"line","p",1,0,{3},events,{4},effects).status!=A::Committed)throw std::runtime_error("commit");});
    {SqliteCommandInbox s(path);auto r=s.commit_producer_command(id,1,1,"line","p",1,0,{3},events,{5},effects);require(r.status==A::Duplicate&&r.receipt&&r.receipt->reply==std::vector<std::uint8_t>{4},"original command receipt");require(s.pending_outbox(id,1,1,16).size()==1,"one effect");require(s.load_recovery_bundle(id,1,1,"line").tail.size()==2,"one journal batch");s.save_snapshot(id,1,1,"line",2,1,{6});digest=s.enable_incremental_journal(id,1,1,"line").digest;}
    kill_after(path,[&](auto& s){if(s.ack_outbox(id,1,1,{1,0},{5})!=OutboxAck::Recorded)throw std::runtime_error("ack");});
    {SqliteCommandInbox s(path);require(s.ack_outbox(id,1,1,{1,0},{5})==OutboxAck::Duplicate,"original acknowledgement");require(s.pending_outbox(id,1,1,16).empty(),"acked effect hidden");}
    kill_after(path,[&](auto& s){if(s.settle_producer(id,1,1,"line","p",0,1).settled!=1)throw std::runtime_error("settle");});
    {SqliteCommandInbox s(path);require(s.settle_producer(id,1,1,"line","p",0,1).settled==1,"settlement retry");require(s.inspect_producer_command(id,1,1,"line","p",1,{3}).status==A::Expired,"settled admission");}
    kill_after(path,[&](auto& s){auto c=s.compact_producer_receipts(id,1,1,"line","p",0,1);if(c.commands!=1||c.effects!=1)throw std::runtime_error("compact");});
    {SqliteCommandInbox s(path);auto c=s.compact_producer_receipts(id,1,1,"line","p",0,1);require(c.through==1&&c.commands==0&&c.effects==0,"compaction retry");require(s.inspect_producer_command(id,1,1,"line","p",1,{3}).status==A::Expired,"reclaimed admission");}
    kill_after(path,[&](auto& s){if(s.truncate_journal(id,1,1,"line",0,2).version!=2)throw std::runtime_error("truncate");});
    {SqliteCommandInbox s(path);require(s.truncate_journal(id,1,1,"line",0,2).version==2,"truncation retry");auto b=s.load_recovery_bundle(id,1,1,"line");require(b.head==2&&b.snapshot&&b.snapshot->digest==digest&&b.tail.empty(),"snapshot after crash");s.retire_activation(id,1,1);require(s.begin_activation(id,1,1).generation==2,"replacement");require(s.commit_producer_command(id,1,2,"line","p",2,2,{},events,{}).receipt->last_version==4,"monotonic append after recovery");}
    std::cout<<"FORGE_PROVIDER_CRASH_HOST_PASS|checks="<<checks<<"|sigkill="<<kills<<"|guest_atto=0\n";
  }catch(...){std::filesystem::remove_all(dir);throw;}
  std::filesystem::remove_all(dir);
}
