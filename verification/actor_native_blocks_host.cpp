#include "runtime/ActorNativeLeaf.hpp"
#include <cassert>
#include <cstdint>
#include <iostream>
#include <limits>
using namespace oresforge::runtime;
extern "C" int oresforge_actor_blocks(ActorStackDomain*,std::int64_t*,std::int64_t,std::int64_t,std::int64_t,std::int64_t);
static std::uint64_t charged=0,calls=0;
extern "C" int oresforge_actor_admit_work(ActorStackDomain* d,std::uint64_t work) noexcept {
  const auto status=admit_native_leaf_work(d,work);
  if(status==ActorLeafStatus::Success){charged+=work;++calls;}
  return static_cast<int>(status);
}
int main(){
  using S=ActorStackDomain::TaskState;
  std::int64_t result=777; int status=-1;
  ActorStackDomain a(1,128*1024,4096,WORK_COUNT);
  assert(a.start_task([&](auto& d){status=oresforge_actor_blocks(&d,&result,1,2,3,4);})==S::Suspended);
  assert(result==777 && status==-1 && charged==512 && calls==4);
  assert(a.resume_task()==S::Finished);
  assert(result==331 && status==0 && charged==WORK_COUNT);
  assert(calls==(WORK_COUNT+127)/128); a.stop();

  charged=calls=0;result=777;status=-1;
  ActorStackDomain b(2,128*1024,4096,WORK_COUNT);
  assert(b.start_task([&](auto& d){status=oresforge_actor_blocks(&d,&result,-4,-6,-2,5);})==S::Suspended);
  assert(charged==512 && result==777);b.request_cancel();
  assert(b.resume_task()==S::Finished && status==1 && result==777 && charged==512);b.stop();

  charged=calls=0;result=777;status=-1;
  ActorStackDomain c(3,128*1024,4096,WORK_COUNT-1);
  assert(c.start_task([&](auto& d){status=oresforge_actor_blocks(&d,&result,1,2,3,4);})==S::Suspended);
  assert(c.resume_task()==S::Finished && status==1 && result==777);
  assert(charged==((WORK_COUNT-1)/128)*128);c.stop();

  charged=calls=0;result=777;status=-1;
  ActorStackDomain e(4,128*1024,4096,WORK_COUNT);
  assert(e.start_task([&](auto& d){status=oresforge_actor_blocks(&d,&result,0,0,std::numeric_limits<std::int64_t>::max(),2);})==S::Finished);
  assert(status==2 && result==777 && charged==128 && calls==1);e.stop();
  std::cout<<"FORGE_ACTOR_NATIVE_BLOCKS_PASS\n";
}
