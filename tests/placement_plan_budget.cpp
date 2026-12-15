#include "atto/flat_placement.hpp"
#include <cstdlib>
#include <iostream>

using namespace atto::forge;
using namespace atto::forge::scalar;
static void require(bool ok) { if (!ok) std::abort(); }
static layout::Decl owner(const std::string& name, unsigned count) {
  layout::Decl d{name,{}};
  for(unsigned i=0;i<count;++i)
    d.fields.push_back({"f"+std::to_string(i),{layout::Kind::scalar,{8,8},0,1}});
  return d;
}
int main() {
  using K=FlatPlacement::Kind;
  unsigned accepted=0,rejected=0;
  for(unsigned unused=0;unused<=10;++unused) for(unsigned root=0;root<=10;++root) {
    FlatPlacement p;
    p.owners={owner("Unused",unused),owner("Root",root)};
    p.widths.assign(root,8);
    p.steps={{K::construct,std::vector<std::int64_t>(root,42)},
             {K::bind},{K::copy_field,{},0},{K::detach},{K::destroy},{K::free}};
    p.result={0};
    const bool expected=unused>=1&&unused<=8&&root>=1&&root<=8;
    const auto result=verify_flat_placement(p);
    require(result.has_value()==expected);
    if(expected) {
      require(*result==42);
      auto invalid=p; invalid.steps[2].field=root;
      require(!verify_flat_placement(invalid));
      invalid=p; invalid.steps[0].values.pop_back();
      require(!verify_flat_placement(invalid));
      invalid=p; invalid.steps.erase(invalid.steps.begin()+3);
      require(!verify_flat_placement(invalid));
      invalid=p; invalid.widths[0]=4;
      require(!verify_flat_placement(invalid));
      ++accepted;
    } else ++rejected;
  }
  require(accepted==64&&rejected==57);
  std::cout<<"FORGE_PLACEMENT_BUDGET accepted="<<accepted<<" rejected="<<rejected<<" malformed_controls="<<accepted*4<<"\n";
}
