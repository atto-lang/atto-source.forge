#include "atto/schema_inheritance_v1.hpp"
#include <iostream>
using namespace atto::forge::schema_v1;
int main() {
  unsigned checks=0;
  auto check=[&](bool yes){if(!yes) throw std::runtime_error("oracle mismatch"); ++checks;};
  auto reject=[&](auto fn){bool denied=false;try{fn();}catch(const std::invalid_argument&){denied=true;}check(denied);};
  auto field=[](bool req,bool nul,int lo,int hi){return IdentifiedField{"age_id",Field{"age",Scalar::i64,req,nul,Interval{lo,hi}}};};
  auto decl=[](std::string name,std::optional<std::string> base,std::vector<IdentifiedField> fs){return Declaration{name,base,false,fs,{},{}};};
  auto base=field(true,false,-2,2), narrow=field(true,false,0,1);
  auto root=decl("root",{}, {base}), child=decl("child","root",{narrow});
  check(compose({child,root},{},{}).at("child").admitted);
  auto altered=child; altered.fields[0].id="other"; reject([&]{compose({root,altered},{},{});});
  altered=child; altered.fields[0].field.name="other"; reject([&]{compose({root,altered},{},{});});
  altered=child; altered.fields[0].field.type=Scalar::boolean; altered.fields[0].field.range={}; reject([&]{compose({root,altered},{},{});});
  altered=child; altered.fields.clear(); check(compose({root,altered},{},{}).at("child").fields.size()==1);
  auto sealed=root; sealed.sealed=true; reject([&]{compose({sealed,child},{},{});});
  root.contracts={"c"}; std::vector<Obligation> obligations{{"c",ObligationKind::contract}};
  auto fail=compose({root,child},obligations,{{"c",{narrow.field}}});
  check(!fail.at("root").admitted && fail.at("child").report.admitted && !fail.at("child").admitted);
  check(!compose({root,child},obligations,{}).at("child").admitted);
  check(compose({root,child},obligations,{{"c",{base.field}}}).at("child").admitted);
  root.interfaces={"i"}; obligations.push_back({"i",ObligationKind::interface});
  check(!compose({root,child},obligations,{{"c",{base.field}}}).at("child").admitted);
  reject([&]{compose({root,child},{},{});});
  std::vector<IdentifiedField> many;
  for(int i=0;i<256;++i){auto n="f"+std::to_string(i);many.push_back({n,Field{n,Scalar::boolean,true,false,{}}});}
  reject([&]{compose({decl("root",{},many),child},{},{});});
  std::vector<IdentifiedField> profiles;
  for(int a=-2;a<=2;++a)for(int b=a;b<=2;++b)for(bool r:{false,true})for(bool n:{false,true})profiles.push_back(field(r,n,a,b));
  auto accepts=[](const Field& f,int v){return v==0?!f.required:v==1?f.nullable:v-5>=f.range->min&&v-5<=f.range->max;};
  unsigned allowed=0,denied=0;
  for(const auto& a:profiles)for(const auto& b:profiles){
    bool expected=true;for(int v=0;v<9;++v)if(accepts(b.field,v)&&!accepts(a.field,v))expected=false;
    bool actual=false;try{actual=compose({decl("root",{},{a}),decl("child","root",{b})},{},{}).at("child").admitted;}catch(const std::invalid_argument&){}
    check(actual==expected);if(actual)++allowed;else ++denied;
  }
  check(allowed==630&&denied==2970);
  unsigned acyclic=0,cyclic=0;
  for(int code=0;code<625;++code){
    int n=code;bool reach[4][4]{};std::vector<Declaration> graph;
    for(int i=0;i<4;++i){int p=n%5-1;n/=5;if(p>=0)reach[i][p]=true;graph.push_back(decl("s"+std::to_string(i),p<0?std::nullopt:std::optional<std::string>{"s"+std::to_string(p)},{}));}
    for(int k=0;k<4;++k)for(int i=0;i<4;++i)for(int j=0;j<4;++j)reach[i][j]=reach[i][j]||(reach[i][k]&&reach[k][j]);
    bool cycle=false;for(int i=0;i<4;++i)cycle=cycle||reach[i][i];
    if(cycle){reject([&]{compose(graph,{},{});});++cyclic;continue;}
    auto result=compose(graph,{},{});std::reverse(graph.begin(),graph.end());auto reversed=compose(graph,{},{});
    for(int i=0;i<4;++i){auto key="s"+std::to_string(i);auto ancestors=result.at(key).ancestors;check(ancestors==reversed.at(key).ancestors);std::sort(ancestors.begin(),ancestors.end());std::vector<std::string> expected;for(int j=0;j<4;++j)if(reach[i][j])expected.push_back("s"+std::to_string(j));check(ancestors==expected);}
    ++acyclic;
  }
  check(acyclic==125&&cyclic==500);
  std::cout<<checks<<" checks; 3600 field pairs; "<<allowed<<" accepted / "<<denied<<" rejected; 625 graphs; "<<acyclic<<" acyclic / "<<cyclic<<" cyclic\n";
}
