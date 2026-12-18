#include "atto/array_physical_layout.hpp"
#include <iostream>
#include <stdexcept>
using namespace atto::forge::array_layout;
using Q=QuotaProfile;
void require(bool ok){if(!ok)throw std::runtime_error("quota profile mismatch");}
int main(){
  std::size_t cases=0,decisions=0,addresses=0,gaps=0;
  const auto max=std::numeric_limits<std::uint64_t>::max();
  for(auto widths:std::vector<std::vector<std::uint64_t>>{{1,2,8},{1,2,4,8}})do{
    std::vector<FieldSpec> fields;for(auto w:widths)fields.push_back({w,w});
    for(std::uint64_t n:{0,1,2,3,5,7,8,9,17,33})for(auto kind:{Kind::aos,Kind::soa,Kind::aosoa})
      for(std::uint32_t lanes=1;lanes<=(kind==Kind::aosoa?1024u:1u);lanes*=2){
        const auto base=make_plan(fields,n,kind,lanes);require(bool(base));
        const auto extent=base->occupied_bytes,reserved=base->allocation_bytes;
        require(base->quota_profile==Q::aligned_reservation&&base->charged_bytes==reserved);
        if(extent!=reserved)++gaps;
        for(auto quota:std::vector<std::uint64_t>{extent?extent-1:0,extent,reserved?reserved-1:0,reserved,max})
          for(auto profile:{Q::occupied,Q::aligned_reservation}){
            const auto charge=profile==Q::occupied?extent:reserved;
            const auto p=make_plan(fields,n,kind,lanes,quota,max,profile);
            require(bool(p)==(quota>=charge));++decisions;
            if(p){require(p->charged_bytes==charge&&p->allocation_bytes==reserved&&p->occupied_bytes==extent&&p->quota_profile==profile);
              for(std::uint64_t row=0;row<n;++row)for(std::size_t f=0;f<fields.size();++f){require(p->field_offset(f,row)==base->field_offset(f,row));++addresses;}}
          }
        if(extent!=reserved){require(!make_plan(fields,n,kind,lanes,extent,extent,Q::occupied));++decisions;}
        ++cases;
      }
  }while(std::next_permutation(widths.begin(),widths.end()));
  require(!make_plan({{8,8},{1,1}},1,Kind::soa,1,9,9,Q::occupied));
  require(make_plan({{8,8},{1,1}},1,Kind::soa,1,9,16,Q::occupied)->charged_bytes==9);
  require(!make_plan({{8,8},{1,1}},1,Kind::soa,1,9,16,Q::aligned_reservation));
  require(!make_plan({{1,1}},0,Kind::aos,1,max,max,static_cast<Q>(99)));
  require(!make_plan({{8,8},{1,1}},max/9,Kind::soa,1,max,max,Q::occupied));
  require(cases==3900&&gaps==145&&decisions==39145);
  std::cout<<"FORGE_QUOTA_PROFILE_PASS cases="<<cases<<" decisions="<<decisions<<" addresses="<<addresses<<" gaps="<<gaps<<'\n';
}
