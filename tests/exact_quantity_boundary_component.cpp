#include "atto/exact_quantity_scale.hpp"
#include <fstream>
#include <iostream>
#include <sstream>
#include <set>
#include <vector>
#include <stdexcept>
using namespace atto::forge::scalar;
static void require(bool ok,const std::string& msg){if(!ok)throw std::runtime_error(msg);}
static std::optional<ExactScale> scale(const std::string& steps){
  ExactScale s{};
  if(steps!="1"){
    std::istringstream input(steps);std::string step;
    while(std::getline(input,step,',')){
      ExactScale k{ScaleUInt(std::stoull(step.substr(1))),ScaleUInt(1)};
      auto next=s.mul(step[0]=='/'?k.inv():k);if(!next)return std::nullopt;s=*next;
    }
  }
  return s;
}
int main(int argc,char**argv){
  require(argc==2,"fixture argument");std::ifstream input(argv[1]);require(bool(input),"fixture open");
  std::string line;std::set<std::string> ids;
  while(std::getline(input,line)){
    if(line.empty()||line[0]=='#')continue;
    std::vector<std::string> r;std::istringstream row(line);std::string field;
    while(std::getline(row,field,'\t'))r.push_back(field);
    require(r.size()==6&&ids.insert(r[0]).second,"bad row");
    auto s=scale(r[2]),t=scale(r[3]);std::string kind="limit",value="-";
    if(s&&t){
      auto result=s->convert(std::stoll(r[1]),*t);
      if(result.error==ExactScale::Error::none){kind="value";value=std::to_string(result.value);}
      else kind=result.error==ExactScale::Error::range?"range":"inexact";
    }
    require(kind==r[4]&&value==r[5],r[0]+": "+kind+" "+value);
  }
  require(ids.size()==28,"incomplete corpus");std::cout<<"FORGE_EXACT_QUANTITY_COMPONENT_PASS 28 cases\n";
}
