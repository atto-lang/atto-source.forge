#include "atto/schema_scalar_contract_v1.hpp"
#include <iostream>
using namespace atto::forge::schema_v1;
int main() {
  unsigned checks=0, pairs=0, accepted=0, rejected=0;
  auto check=[&](bool yes){ if (!yes) throw std::runtime_error("test mismatch"); ++checks; };
  auto reject=[&](auto f){ bool bad=false; try{ f(); } catch(const std::invalid_argument&){bad=true;} check(bad); };
  std::vector<std::optional<Field>> profiles{std::nullopt};
  for(int a=-2;a<=2;++a) for(int b=a;b<=2;++b) for(bool req:{false,true}) for(bool nul:{false,true})
    profiles.push_back(Field{"age",Scalar::i64,req,nul,Interval{a,b}});
  auto members=[](const std::optional<Field>& f,int v,bool open){
    if(!f) return open || v==0;
    if(v==0) return !f->required;
    if(v==1) return f->nullable;
    return v-5>=f->range->min && v-5<=f->range->max;
  };
  auto fields=[](const std::optional<Field>& f){ return f?std::vector<Field>{*f}:std::vector<Field>{}; };
  for(const auto& w:profiles) for(const auto& r:profiles){
    bool expected=true;
    for(int v=0;v<9;++v) if(members(w,v,false)&&!members(r,v,true)) {expected=false;break;}
    auto actual=verify(fields(w),{"c"},{{"c",fields(r)}}).admitted;
    check(actual==expected); ++pairs;
    if(w&&r){if(actual) ++accepted;else ++rejected;}
  }
  check(pairs==3721 && accepted==630 && rejected==2970);
  Field narrow{"age",Scalar::i64,true,false,Interval{0,1}};
  Field wide{"age",Scalar::i64,true,false,std::nullopt};
  check(entails(narrow,wide)); check(!entails(wide,narrow));
  check(verify({narrow},{"c","d"},{{"c",{wide}},{"d",{}}}).admitted);
  check(verify({narrow},{"c"},{}).contracts.at("c")==Status::unknown);
  check(!verify({narrow},{"c"},{}).admitted);
  check(!verify({narrow},{"c"},{{"c",{{"age",Scalar::string,true,false,{}}}}}).admitted);
  check(!verify({narrow},{"c","d"},{{"c",{wide}},{"d",{{"age",Scalar::i64,true,false,Interval{0,0}}}}}).admitted);
  check(entails(Field{"age",Scalar::i64,true,false,Interval{INT64_MIN,INT64_MAX}},wide));
  reject([&]{verify({narrow,narrow},{},{});});
  reject([&]{verify({narrow},{"c","c"},{});});
  reject([&]{verify({narrow},{},{{"c",{}},{"c",{}}});});
  reject([&]{verify({}, {}, {{"c",{{"age",Scalar::i64,true,false,Interval{1,0}}}}});});
  reject([&]{verify({{"age",Scalar::boolean,true,false,Interval{0,1}}},{},{});});
  reject([&]{verify({{"age",static_cast<Scalar>(99),true,false,{}}},{},{});});
  reject([&]{verify({{"bad-name",Scalar::i64,true,false,{}}},{},{});});
  reject([&]{verify(std::vector<Field>(257,narrow),{},{});});
  std::cout<<checks<<" checks; "<<pairs<<" pairs; declared profiles "<<accepted<<" accepted / "<<rejected<<" rejected\n";
}
