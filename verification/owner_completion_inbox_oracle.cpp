#include "runtime/OwnerCompletionInbox.hpp"
#include <cstdint>
#include <deque>
#include <iostream>
#include <stdexcept>
using namespace oreslang::runtime;
struct CallbackError {};
static void require(bool yes){if(!yes)throw std::runtime_error("oracle mismatch");}
struct Counts{std::uint64_t scripts=0,steps=0,nested=0,active_denial=0,throws=0;};
template<std::size_t C> void run(Counts& stats){
 using I=OwnerCompletionInbox<C>;
 constexpr unsigned cases=46656; // 6^6 scripts
 for(unsigned script=0;script<cases;++script){
  I box;std::deque<std::uint64_t> q;bool sealed=false;unsigned code=script;std::uint64_t next=1;
  auto status=[&](bool active){require(box.try_status()==(!sealed?I::Status::open:(!q.empty()||active?I::Status::pending:I::Status::drained)));};
  auto post=[&](bool active){const auto id=next++;const bool full=q.size()+unsigned(active)>=C;auto expected=sealed?I::Post::sealed:full?I::Post::full:I::Post::accepted;require(box.try_post({id,1,id*3})==expected);if(expected==I::Post::accepted)q.push_back(id);if(active&&!sealed&&full)++stats.active_denial;};
  for(unsigned k=0;k<6;++k){unsigned op=code%6;code/=6;++stats.steps;
   if(op==0)post(false);
   else if(op==3){require(box.try_seal()==I::Seal::sealed);sealed=true;}
   else {const bool available=!q.empty();bool called=false,thrown=false;try{
    auto actual=box.try_drain_one([&](auto record){require(available&&!called);called=true;auto id=q.front();q.pop_front();require(record.ticket==id&&record.generation==1&&record.value==id*3);status(true);
     require(box.try_drain_one([](auto){require(false);})==I::Drain::busy);++stats.nested;
     if(op==4)post(true);
     if(op==5){require(box.try_seal()==I::Seal::sealed);sealed=true;status(true);}
     if(op==2)throw CallbackError{};
    });require(actual==(available?I::Drain::ran:I::Drain::empty));
   }catch(const CallbackError&){thrown=true;++stats.throws;}
   require(called==available&&thrown==(available&&op==2));}
   status(false);
  }
  while(!q.empty()){auto id=q.front();q.pop_front();require(box.try_drain_one([&](auto r){require(r.ticket==id);})==I::Drain::ran);}
  require(box.try_drain_one([](auto){require(false);})==I::Drain::empty);status(false);++stats.scripts;
 }
}
int main(){Counts c;run<1>(c);run<2>(c);run<3>(c);require(c.scripts==139968&&c.steps==839808&&c.active_denial>0&&c.throws>0);std::cout<<"scripts="<<c.scripts<<" steps="<<c.steps<<" nested="<<c.nested<<" active_denials="<<c.active_denial<<" throws="<<c.throws<<'\n';}
