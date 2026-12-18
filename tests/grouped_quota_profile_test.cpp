#include "atto/grouped_array_layout.hpp"
#include <iostream>
#include <stdexcept>
#include <numeric>
using namespace atto::forge::array_layout;
using Q=QuotaProfile;
static void require(bool b){if(!b)throw std::runtime_error("grouped quota mismatch");}
int main(){
  std::size_t cases=0,decisions=0,cells=0,gaps=0;
  const auto max=std::numeric_limits<std::uint64_t>::max();
  for(const auto& fields:std::vector<std::vector<FieldSpec>>{{{1,1},{8,8},{2,2}},{{1,1},{8,8},{2,2},{4,4}}}){
    std::vector<std::uint32_t> order(fields.size());std::iota(order.begin(),order.end(),0);
    do{for(unsigned mask=0;mask<(1u<<(fields.size()-1));++mask){
      std::vector<std::vector<std::uint32_t>> groups(1);
      for(std::size_t i=0;i<order.size();++i){groups.back().push_back(order[i]);if(i+1<order.size()&&(mask&(1u<<i)))groups.emplace_back();}
      for(std::uint64_t rows:{0,1,2,3,5,7,8,9,17,33}){
        const auto base=GroupedPlan::make(fields,rows,groups);require(bool(base));
        auto extent=base->occupied_bytes(),reserve=extent;
        while(reserve%base->allocation_alignment())++reserve;
        require(base->allocation_bytes()==reserve&&base->charged_bytes()==reserve&&base->quota_profile()==Q::aligned_reservation);
        if(extent!=reserve)++gaps;
        for(auto quota:std::vector<std::uint64_t>{extent?extent-1:0,extent,reserve?reserve-1:0,reserve,max})for(auto profile:{Q::occupied,Q::aligned_reservation}){
          const auto charge=profile==Q::occupied?extent:reserve;
          const auto p=GroupedPlan::make(fields,rows,groups,quota,max,profile);
          require(bool(p)==(quota>=charge));++decisions;
          if(p){require(p->charged_bytes()==charge&&p->allocation_bytes()==reserve&&p->occupied_bytes()==extent&&p->quota_profile()==profile);
            for(std::uint64_t row=0;row<rows;++row)for(std::size_t f=0;f<fields.size();++f){require(p->field_offset(f,row)==base->field_offset(f,row));++cells;}}
        }
        if(extent!=reserve){require(!GroupedPlan::make(fields,rows,groups,extent,extent,Q::occupied));++decisions;}
        ++cases;
      }
    }}while(std::next_permutation(order.begin(),order.end()));
  }
  require(!GroupedPlan::make({{8,8},{1,1}},1,{{0},{1}},9,9,Q::occupied));
  require(GroupedPlan::make({{8,8},{1,1}},1,{{0},{1}},9,16,Q::occupied)->charged_bytes()==9);
  require(!GroupedPlan::make({{8,8},{1,1}},1,{{0},{1}},9,16,Q::aligned_reservation));
  require(!GroupedPlan::make({{1,1}},0,{{0}},max,max,static_cast<Q>(99)));
  require(!GroupedPlan::make({{8,8},{1,1}},max/9,{{0},{1}},max,max,Q::occupied));
  require(!GroupedPlan::make({{1,1},{1,1}},1,{{0},{1,0}}));
  require(cases==2160&&gaps==653&&decisions==22253);
  std::cout<<"GROUPED_QUOTA_PASS cases="<<cases<<" decisions="<<decisions<<" cells="<<cells<<" gaps="<<gaps<<'\n';
}
