#include "runtime/ActorNativeLeaf.hpp"
#include <cassert>
#include <cstdint>
#include <iostream>
#include <limits>
using oresforge::runtime::ActorStackDomain;
extern "C" int oresforge_actor_leaf(ActorStackDomain*,std::int64_t*,
    std::int64_t,std::int64_t,std::int64_t,std::int64_t);
static std::uint64_t admitted=0;
extern "C" int oresforge_actor_admit_work(ActorStackDomain* d,std::uint64_t work) noexcept {
  auto status=oresforge::runtime::admit_native_leaf_work(d,work);
  if(status==oresforge::runtime::ActorLeafStatus::Success) admitted+=work;
  return static_cast<int>(status);
}
int main() {
  ActorStackDomain domain(1,128*1024,4096,1024);
  std::int64_t result=777;
  int status=-1;
  assert(oresforge_actor_leaf(&domain,&result,1,2,3,4)==1 && result==777);
  assert(oresforge_actor_leaf(nullptr,&result,1,2,3,4)==3 && result==777);
  assert(domain.start_task([&](auto& d){
    for(int i=0;i<4;++i) (void)d.charge_work(127); // 508 work
    status=oresforge_actor_leaf(&d,&result,1,2,3,4);
    assert(status==0 && result==11);
    status=oresforge_actor_leaf(&d,&result,-4,-6,-2,5);
    assert(status==0 && result==-8);
    status=oresforge_actor_leaf(&d,&result,0,0,std::numeric_limits<std::int64_t>::max(),2);
    assert(status==2 && result==-8);
  })==ActorStackDomain::TaskState::Suspended);
  assert(result==777 && status==-1 && admitted==0);
  assert(domain.resume_task()==ActorStackDomain::TaskState::Finished);
  assert(status==2 && admitted>0);
  domain.stop();
  ActorStackDomain cancelled(2,128*1024,4096,1024);
  result=777; status=-1;
  assert(cancelled.start_task([&](auto& d){
    for(int i=0;i<4;++i) (void)d.charge_work(127);
    status=oresforge_actor_leaf(&d,&result,1,2,3,4);
  })==ActorStackDomain::TaskState::Suspended);
  const auto before=admitted;
  cancelled.request_cancel();
  assert(cancelled.resume_task()==ActorStackDomain::TaskState::Finished);
  assert(status==1 && result==777 && admitted==before);
  cancelled.stop();
  ActorStackDomain exhausted(3,128*1024,4096,1);
  assert(exhausted.start_task([&](auto& d){
    status=oresforge_actor_leaf(&d,&result,1,2,3,4);
  })==ActorStackDomain::TaskState::Finished);
  assert(status==1 && result==777 && admitted==before);
  exhausted.stop();
  std::cout<<"FORGE_ACTOR_NATIVE_LEAF_PASS\n";
}
