#include "atto/schema_source_v1.hpp"
#include <iostream>
using namespace atto::forge::schema_v1;
int main() {
  unsigned checks=0;
  auto check=[&](bool yes){if(!yes)throw std::runtime_error("source oracle mismatch");++checks;};
  auto reject=[&](auto f){bool bad=false;try{f();}catch(const std::invalid_argument&){bad=true;}check(bad);};
  const std::vector<Identity> ids{{"b","name"},{"a","age"}};
  const std::string source="define schema user as optional nullable string name; i64 age; end";
  const std::string expected=R"({"objects":[{"fields":[{"id":"a","name":"age","nullable":false,"required":true,"type":"i64"},{"id":"b","name":"name","nullable":true,"required":false,"type":"string"}],"id":"u","kind":"record","name":"user"}],"profile":"data","schema":"atto.schema-ir.scalar.v1"})";
  auto parse=[&](std::string_view s){return inspect_schema_source(s,"u","user",ids);};
  check(parse(source)==expected);
  check(parse("define\r\nschema user as\t i64 age; optional nullable string name; end")==expected);
  for(const auto* bad:{"define pub schema user as i64 age; string name; end","define schema user extends base as i64 age; string name; end","define schema user implements i as i64 age; string name; end","define schema user conforms c as i64 age; string name; end","define schema user as i64 age; i64 age; end","define schema user as i64 age string name; end","define schema user as i64 age; nullable optional string name; end","define schema user as i64 age; f64 name; end","define schema user as i64 age; string name; end end","define schema user as i64 age; string name;","define schema user as i64 age; string name; end //comment","define schema user as i64 age; string name; end /*comment*/","define schema user as i64 age; string name; end;","define schema user as i64 age; string name; end\x7f","define schema user as i64 age; string name; end\xc3\xa9","define schema user as i64 age; string name; end \xE2\x80\xAE","define schema user as i64 age; string susp; end"})reject([&]{parse(bad);});
  reject([&]{parse(std::string(source)+std::string(1,'\0'));});
  reject([&]{parse(std::string(16385,' ')+source);});
  reject([&]{inspect_schema_source(source,"u","other",ids);});
  reject([&]{inspect_schema_source(source,"u","user",{{"a","age"}});});
  reject([&]{inspect_schema_source(source,"u","user",{{"a","age"},{"a","name"}});});
  reject([&]{inspect_schema_source(source,"u","user",{{"a","age"},{"b","name"},{"c","extra"}});});
  reject([&]{inspect_schema_source(source,"bad-id","user",ids);});
  struct Profile{std::string type;bool required,nullable;};
  std::vector<Profile> profiles;
  for(const auto* type:{"bool","i64","string","bytes"})for(bool req:{false,true})for(bool nul:{false,true})profiles.push_back({type,req,nul});
  auto field=[](const Profile& p,std::string name){return std::string(p.required?"":"optional ")+(p.nullable?"nullable ":"")+p.type+" "+name+"; ";};
  auto json=[](const Profile& p,std::string id,std::string name){return "{\"id\":\""+id+"\",\"name\":\""+name+"\",\"nullable\":"+(p.nullable?"true":"false")+",\"required\":"+(p.required?"true":"false")+",\"type\":\""+p.type+"\"}";};
  for(const auto& a:profiles)for(const auto& b:profiles){
    const std::string oracle="{\"objects\":[{\"fields\":["+json(a,"a","age")+","+json(b,"b","name")+"],\"id\":\"u\",\"kind\":\"record\",\"name\":\"user\"}],\"profile\":\"data\",\"schema\":\"atto.schema-ir.scalar.v1\"}";
    check(parse("define schema user as "+field(a,"age")+field(b,"name")+"end")==oracle);
    check(inspect_schema_source("define schema user as "+field(b,"name")+field(a,"age")+"end","u","user",{{"a","age"},{"b","name"}})==oracle);
  }
  check(inspect_schema_source("define schema user as end","u","user",{}).find("\"fields\":[]")!=std::string::npos);
  std::string many="define schema user as ";std::vector<Identity> many_ids;
  for(int i=0;i<256;++i){auto n="f"+std::to_string(i);many+="optional nullable i64 "+n+"; ";many_ids.push_back({n,n});}
  check(!inspect_schema_source(many+"end","u","user",many_ids).empty());
  many+="i64 extra; ";many_ids.push_back({"extra","extra"});reject([&]{inspect_schema_source(many+"end","u","user",many_ids);});
  // Independent finite grammar oracle: only empty, optional, nullable,
  // and optional-then-nullable sequences are valid, for every scalar kind.
  unsigned sequences=0, admitted=0;
  for(const auto* type:{"bool","i64","string","bytes"})for(unsigned len=0;len<=4;++len)for(unsigned bits=0;bits<(1u<<len);++bits){
    std::string modifiers;
    for(unsigned i=0;i<len;++i)modifiers+=((bits>>i)&1u)?"nullable ":"optional ";
    bool expect=len<=1||(len==2&&bits==2);
    bool actual=false;
    try{inspect_schema_source("define schema user as "+modifiers+type+" age; end","u","user",{{"a","age"}});actual=true;}catch(const std::invalid_argument&){}
    check(actual==expect);++sequences;if(actual)++admitted;
  }
  check(sequences==124&&admitted==16);
  const std::string at_limit=source+std::string(16384-source.size(),' ');
  check(parse(at_limit)==expected);
  reject([&]{parse(at_limit+" ");});
  std::cout<<checks<<" source checks; 256 ordered profiles; "<<sequences<<" modifier sequences, "<<admitted<<" admitted\n";
}
