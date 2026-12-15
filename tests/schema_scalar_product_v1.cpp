#include "atto/schema_scalar_contract_v1.hpp"
#include <iostream>
using namespace atto::forge::schema_v1;
int main() {
  // Distinct abstract scalar kinds; 0 absent, 1 null, 2..4 integers -2,0,2,
  // 5 bool, 6 string, 7 bytes. Every scalar has a nonempty representative domain.
  using Profile=std::optional<Field>;
  std::vector<Profile> profiles{std::nullopt};
  for(auto t:{Scalar::boolean,Scalar::i64,Scalar::string,Scalar::bytes})
    for(bool required:{false,true}) for(bool nullable:{false,true})
      profiles.push_back(Field{"a",t,required,nullable,t==Scalar::i64?std::optional<Interval>{{-1,1}}:std::nullopt});
  auto accepts=[](const Profile& f,int v,bool open){
    if(!f) return open || v==0;
    if(v==0) return !f->required;
    if(v==1) return f->nullable;
    switch(f->type){
      case Scalar::i64: return v==3;
      case Scalar::boolean: return v==5;
      case Scalar::string: return v==6;
      case Scalar::bytes: return v==7;
    }
    return false;
  };
  struct Product { std::size_t a,b; std::vector<Field> fields; };
  std::vector<Product> products;
  for(std::size_t a=0;a<profiles.size();++a) for(std::size_t b=0;b<profiles.size();++b){
    Product p{a,b,{}};
    if(profiles[a]) p.fields.push_back(*profiles[a]);
    if(profiles[b]) {auto f=*profiles[b]; f.name="b"; p.fields.push_back(f);}
    products.push_back(p);
  }
  unsigned count=0,admit=0;
  for(const auto& w:products) for(const auto& r:products){
    bool expected=true;
    for(int a=0;a<8;++a) for(int b=0;b<8;++b)
      if(accepts(profiles[w.a],a,false)&&accepts(profiles[w.b],b,false)&&
         !(accepts(profiles[r.a],a,true)&&accepts(profiles[r.b],b,true))) expected=false;
    const bool actual=verify(w.fields,{"c"},{{"c",r.fields}}).admitted;
    if(actual!=expected) throw std::runtime_error("product oracle mismatch");
    ++count; if(actual) ++admit;
  }
  if(count!=83521) throw std::runtime_error("incomplete enumeration");
  std::cout<<count<<" product pairs; "<<admit<<" admitted / "<<count-admit<<" denied\n";
}
