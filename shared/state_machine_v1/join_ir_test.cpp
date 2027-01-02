#include "typed.hpp"
#include <fstream>
#include <iterator>
#include <stdexcept>
using namespace atto::state_machine_v1;

static void require(bool ok) {
  if (!ok) throw std::runtime_error("invalid sequential ownership IR");
}

int main() {
  std::ifstream file("sequential.atto");
  std::string source{std::istreambuf_iterator<char>(file),{}};
  require(!source.empty());
  auto check=[&](std::size_t paid, std::size_t packed) {
    auto ir=ProgramParser(source).parse();
    require(ir.joins.size()==2 && ir.join && ir.join->inputs==ir.joins[0].inputs);
    require(ir.joins[0].binding.text=="paid" && ir.joins[1].binding.text=="packed");
    require(ir.joins[0].inputs.size()==paid && ir.joins[1].inputs.size()==packed);
    for (const auto& join:ir.joins) {
      std::set<std::size_t> seen;
      for (const auto& [leaf,slot]:join.inputs) {
        const auto& node=ir.decisions.at(leaf);
        require(node.condition==no_owner && seen.insert(leaf).second);
        require(node.owners.at(slot).state==join.state);
        require(node.owners.at(slot+1).predecessor==slot);
      }
    }
  };
  check(4,4);
  const std::string arm="Order.express(take! paid, cash);";
  source.replace(source.find(arm),arm.size(),
    "const x = "+arm+" const y = Order.ship(take! x); return y.tag;");
  check(4,2);
  require(ProgramParser::starts_machine("// header\n"+source));
  require(!ProgramParser::starts_machine("// define state_machine Fake as\nfnc main()"));
}
