#include "runtime/durable_producer_progress_v1.hpp"
#include <iostream>
using namespace oresforge::runtime::durable;
using A=ProducerAdmissionV1;
static std::uint64_t checks=0;
static void require(bool ok){if(!ok)throw std::runtime_error("producer rule mismatch");++checks;}
template<class F>static bool rejects(F f){try{f();return false;}catch(const std::invalid_argument&){return true;}}
int main(){
  for(std::uint64_t a=0;a<=64;++a)for(std::uint64_t h=0;h<=a;++h){
    for(std::uint64_t n=1;n<=66;++n){
      const A want=n> a+1?A::Gap:n==a+1?A::Next:n>h?A::Duplicate:A::Expired;
      require(producer_admission_v1({a,h},n)==want);
    }
    for(std::uint64_t e=0;e<=66;++e)for(std::uint64_t t=0;t<=66;++t){
      bool want=false;
      if(t==h&&e<=h)want=true;
      if(e==h&&t<=a&&t>h&&t-h<=32)want=true;
      require(producer_settlement_fits_v1({a,h},e,t)==want);
    }
  }
  constexpr std::uint64_t max=INT64_MAX;
  require(producer_admission_v1({max-1,max-2},max)==A::Next);
  require(producer_admission_v1({max,max-1},max)==A::Duplicate);
  require(producer_admission_v1({max,max},max)==A::Expired);
  require(producer_settlement_fits_v1({max,max-32},max-32,max));
  require(!producer_settlement_fits_v1({max,max-33},max-33,max));
  require(rejects([&]{producer_admission_v1({max+1,0},1);}));
  require(rejects([&]{producer_admission_v1({0,1},1);}));
  require(rejects([&]{producer_admission_v1({0,0},0);}));
  require(rejects([&]{producer_admission_v1({max,max},max+1);}));
  require(!producer_settlement_fits_v1({max+1,0},0,1));
  require(!producer_settlement_fits_v1({0,1},0,1));
  std::cout<<"FORGE_PRODUCER_PROGRESS_HOST_PASS|checks="<<checks<<"|guest_atto=0\n";
}
