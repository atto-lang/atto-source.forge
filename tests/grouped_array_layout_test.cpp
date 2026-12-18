#include "atto/grouped_array_layout.hpp"
#include <algorithm>
#include <iostream>
#include <numeric>
#include <stdexcept>
using namespace atto::forge::array_layout;
using Groups = std::vector<std::vector<std::uint32_t>>;
void require(bool v) { if (!v) throw std::runtime_error("grouped geometry mismatch"); }
int main() {
  std::size_t cases=0, cells=0, quotas=0, padding=0;
  for (const auto& widths : {std::vector<std::uint64_t>{1,8,2}, std::vector<std::uint64_t>{1,8,2,4}}) {
    std::vector<FieldSpec> fields; for (auto w:widths) fields.push_back({w,w});
    std::vector<std::uint32_t> order(fields.size()); std::iota(order.begin(),order.end(),0u);
    do {
      for (std::uint32_t cuts=0; cuts<(1u<<(fields.size()-1)); ++cuts) {
        Groups groups(1);
        for (std::size_t i=0;i<order.size();++i) { groups.back().push_back(order[i]); if(i+1<order.size()&&(cuts&(1u<<i))) groups.emplace_back(); }
        for (std::uint64_t n:{0,1,2,3,5,7,8,9,17,33}) {
          const auto plan=GroupedPlan::make(fields,n,groups); require(bool(plan));
          require(plan->segments().size()==groups.size());
          std::uint64_t cursor=0,max_align=1;
          const auto pad=[&](std::uint64_t a){while(cursor%a)++cursor;};
          for(std::size_t g=0;g<groups.size();++g) {
            std::uint64_t a=1;for(auto f:groups[g])a=std::max(a,widths[f]);max_align=std::max(max_align,a);
            pad(a); const auto base=cursor;
            for(std::uint64_t r=0;r<n;++r){for(auto f:groups[g]){pad(widths[f]);require(plan->field_offset(f,r)==cursor);cursor+=widths[f];++cells;}pad(a);}
            const auto& s=plan->segments()[g];require(s.base==base&&s.bytes==cursor-base&&s.alignment==a);
            if(n)require(s.stride*n==s.bytes);
          }
          require(plan->occupied_bytes()==cursor);const auto occupied=cursor;pad(max_align);
          require(plan->allocation_bytes()==cursor&&plan->allocation_alignment()==max_align);
          if(cursor!=occupied)++padding;
          require(!plan->field_offset(0,n)&&!plan->field_offset(fields.size(),0));
          if(cursor){require(bool(GroupedPlan::make(fields,n,groups,cursor)));require(!GroupedPlan::make(fields,n,groups,cursor-1));quotas+=2;}
          ++cases;
        }
      }
    }while(std::next_permutation(order.begin(),order.end()));
  }
  const std::vector<FieldSpec> fields{{1,1},{8,8},{2,2}};
  for(const auto& bad:std::vector<Groups>{{},{{}},{{0,1}},{{0,1},{1,2}},{{0,1,3}},{{0,1,2},{}}})require(!GroupedPlan::make(fields,1,bad));
  require(!GroupedPlan::make(fields,UINT64_MAX,{{0,1},{2}},UINT64_MAX));
  require(!GroupedPlan::make({{1,3}},1,{{0}}));
  require(cases==2160);
  std::cout<<"GROUPED_PASS cases="<<cases<<" cells="<<cells<<" quotas="<<quotas<<" trailing_padding="<<padding<<'\n';
}
