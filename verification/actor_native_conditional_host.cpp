#include "runtime/ActorNativeLeaf.hpp"
#include <cassert>
#include <cstdint>
#include <limits>
#include <iostream>
using namespace oresforge::runtime;
extern "C" int oresforge_actor_conditional(ActorStackDomain*,std::int64_t*,std::int64_t,std::int64_t,std::int64_t,std::int64_t);
static unsigned charged=0;
extern "C" int oresforge_actor_admit_work(ActorStackDomain* d,std::uint64_t w) noexcept {
  const auto s=admit_native_leaf_work(d,w);
  if(s==ActorLeafStatus::Success){assert(w==1);++charged;}
  return static_cast<int>(s);
}
int main(){
  using S=ActorStackDomain::TaskState;
  auto max=std::numeric_limits<std::int64_t>::max();
  std::int64_t out=777;int rc=-1;
  ActorStackDomain a(1,128*1024,4096,6);
  assert(a.start_task([&](auto& d){rc=oresforge_actor_conditional(&d,&out,0,max,0,0);})==S::Finished);
  assert(rc==0 && out==42 && charged==6);a.stop();
  charged=0;out=777;
  ActorStackDomain b(2,128*1024,4096,8);
  assert(b.start_task([&](auto& d){rc=oresforge_actor_conditional(&d,&out,-1,14,0,0);})==S::Finished);
  assert(rc==0 && out==42 && charged==8);b.stop();
  charged=0;out=777;
  ActorStackDomain c(3,128*1024,4096,8);
  assert(c.start_task([&](auto& d){rc=oresforge_actor_conditional(&d,&out,-1,max,0,0);})==S::Finished);
  assert(rc==2 && out==777 && charged==7);c.stop();
  charged=0;out=777;
  ActorStackDomain e(4,128*1024,4096,520);
  assert(e.start_task([&](auto& d){
    for(int i=0;i<4;++i)(void)d.charge_work(127);
    rc=oresforge_actor_conditional(&d,&out,-1,14,0,0);
  })==S::Suspended);
  assert(charged==4 && out==777);e.request_cancel();
  assert(e.resume_task()==S::Finished && rc==1 && out==777 && charged==4);e.stop();
  charged=0;out=777;
  ActorStackDomain f(5,128*1024,4096,5);
  assert(f.start_task([&](auto& d){rc=oresforge_actor_conditional(&d,&out,0,max,0,0);})==S::Finished);
  assert(rc==1 && out==777 && charged==5);f.stop();
  std::cout<<"FORGE_ACTOR_CONDITIONAL_PASS\n";
}
