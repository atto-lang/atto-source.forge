#include "oreslang/runtime/NativeSelectContinuationFence.hpp"
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <vector>
using Fence=oreslang::runtime::NativeSelectContinuationFence<2>;
void require(bool ok){if(!ok)throw std::runtime_error("lease oracle mismatch");}
struct Entry{Fence::Ticket ticket;bool live;};
int main(){
 constexpr unsigned traces=32768,depth=5;
 std::uint64_t transitions=0;
 for(unsigned trace=0;trace<traces;++trace){
  Fence f(1),foreign(1);auto foreign_ticket=foreign.register_continuation(1);
  unsigned code=trace;std::uint64_t gen=1;bool closed=false;
  std::vector<Entry> tickets;std::vector<Fence::Execution> leases;
  for(unsigned i=0;i<depth;++i){
   unsigned op=code%8;code/=8;
   std::size_t pending=0;for(auto const&t:tickets)pending+=t.live;
   switch(op){
    case 0:{auto r=f.try_register_continuation(gen);
     auto want=closed?Fence::AdmissionStatus::closed:pending+leases.size()==2?Fence::AdmissionStatus::capacity_exhausted:Fence::AdmissionStatus::accepted;
     require(r.status==want);if(want==Fence::AdmissionStatus::accepted)tickets.push_back({std::move(r.ticket),true});break;}
    case 1:case 2:{if(!tickets.empty()){auto&t=op==1?tickets.front():tickets.back();auto lease=f.try_claim(t.ticket);
      require(lease.valid()==(t.live&&!closed));if(lease.valid()){require(lease.generation()==gen);leases.push_back(std::move(lease));t.live=false;}}break;}
    case 3:if(!tickets.empty()){auto&t=tickets.front();require(t.ticket.close()==t.live);t.live=false;}break;
    case 4:if(!leases.empty()){require(leases.back().close());leases.pop_back();}break;
    case 5:{bool allowed=!closed&&leases.empty();require(f.advance(gen)==allowed);if(allowed){++gen;for(auto&t:tickets)t.live=false;}break;}
    case 6:require(f.close()==!closed);closed=true;for(auto&t:tickets)t.live=false;break;
    case 7:require(!f.try_claim(foreign_ticket).valid());require(foreign.pending_tickets()==1);
      require(f.try_register_continuation(gen+1).status==(closed?Fence::AdmissionStatus::closed:Fence::AdmissionStatus::stale_generation));break;
   }
   pending=0;for(auto const&t:tickets)pending+=t.live;
   require(f.pending_tickets()==pending&&f.executing()==leases.size()&&pending+leases.size()<=2);
   require(f.retirement_ready()==(closed&&pending==0&&leases.empty()));
   ++transitions;
  }
 }
 require(transitions==163840);
 std::cout<<"CONTINUATION_FENCE_REFINEMENT traces="<<traces<<" transitions="<<transitions<<"\n";
}
