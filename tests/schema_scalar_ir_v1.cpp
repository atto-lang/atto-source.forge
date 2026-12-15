#include "atto/schema_scalar_ir_v1.hpp"
#include <iostream>
using namespace atto::forge::schema_v1;
int main() {
  unsigned checks=0;
  auto check=[&](bool yes){if(!yes)throw std::runtime_error("IR oracle mismatch");++checks;};
  auto reject=[&](auto f){bool bad=false;try{f();}catch(const std::invalid_argument&){bad=true;}check(bad);};
  Declaration d{"user",{},false,{{"b",{"name",Scalar::string,false,true,{}}},{"a",{"age",Scalar::i64,true,false,{}}}},{},{}};
  const std::string expected=R"({"objects":[{"fields":[{"id":"a","name":"age","nullable":false,"required":true,"type":"i64"},{"id":"b","name":"name","nullable":true,"required":false,"type":"string"}],"id":"u","kind":"record","name":"user"}],"profile":"data","schema":"atto.schema-ir.scalar.v1"})";
  check(canonical_scalar_ir(d,"u")==expected);
  auto copy=d;copy.base="base";reject([&]{canonical_scalar_ir(copy,"u");});
  copy=d;copy.sealed=true;reject([&]{canonical_scalar_ir(copy,"u");});
  copy=d;copy.contracts={"c"};reject([&]{canonical_scalar_ir(copy,"u");});
  copy=d;copy.interfaces={"i"};reject([&]{canonical_scalar_ir(copy,"u");});
  copy=d;copy.fields[1].field.range=Interval{0,1};reject([&]{canonical_scalar_ir(copy,"u");});
  copy=d;copy.fields[0].id="a";reject([&]{canonical_scalar_ir(copy,"u");});
  copy=d;copy.fields[0].field.name="age";reject([&]{canonical_scalar_ir(copy,"u");});
  reject([&]{canonical_scalar_ir(d,"bad\"id");});
  struct Profile{Scalar type;std::string spelling;bool required,nullable;};
  std::vector<Profile> profiles;
  for(const auto& [t,s]:std::map<Scalar,std::string>{{Scalar::boolean,"bool"},{Scalar::i64,"i64"},{Scalar::string,"string"},{Scalar::bytes,"bytes"}})
    for(bool req:{false,true})for(bool nul:{false,true})profiles.push_back({t,s,req,nul});
  auto as_json=[](const Profile& p,std::string id,std::string name){return "{\"id\":\""+id+"\",\"name\":\""+name+"\",\"nullable\":"+(p.nullable?"true":"false")+",\"required\":"+(p.required?"true":"false")+",\"type\":\""+p.spelling+"\"}";};
  for(const auto& a:profiles)for(const auto& b:profiles){
    copy=d;copy.fields={{"a",{"age",a.type,a.required,a.nullable,{}}},{"b",{"name",b.type,b.required,b.nullable,{}}}};
    const std::string oracle="{\"objects\":[{\"fields\":["+as_json(a,"a","age")+","+as_json(b,"b","name")+"],\"id\":\"u\",\"kind\":\"record\",\"name\":\"user\"}],\"profile\":\"data\",\"schema\":\"atto.schema-ir.scalar.v1\"}";
    check(canonical_scalar_ir(copy,"u")==oracle);std::reverse(copy.fields.begin(),copy.fields.end());check(canonical_scalar_ir(copy,"u")==oracle);
  }
  copy=d;copy.fields.clear();check(canonical_scalar_ir(copy,"u").find("\"fields\":[]")!=std::string::npos);
  std::cout<<checks<<" IR checks; 256 ordered profiles in both field orders\n";
}
