"""Instrument the real header in a temporary directory; never change production code."""
from pathlib import Path
import subprocess
import tempfile
import sys

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'include/atto/runtime_parking_effects.hpp'


def once(text, old, new):
    if text.count(old) != 1:
        raise RuntimeError('instrumentation anchor changed: ' + old)
    return text.replace(old, new)


def instrument(text, name, mutant=False):
    text = once(text, 'namespace atto {', 'namespace ' + name + ' {')
    text = once(text, 'inline std::vector<ParkingEffects> infer_parking(',
                'inline auto infer_parking(')
    text = once(text, '  while(!work.empty()) {',
                '  std::size_t pops=0;\n  while(!work.empty()) {\n'
                '    if(++pops>4*n) throw std::runtime_error("worklist rank exceeded");')
    text = once(text, '  return rows;', '  return std::pair{rows,pops};')
    if mutant:
        text = once(text, 'work.push_back(caller);',
                    'for(int k=0;k<9;++k)work.push_back(caller);')
    return '#include <utility>\n' + text


PROGRAM = r'''
#include "include/atto/runtime_parking_effects.hpp"
#include "measured.hpp"
#include "mutant.hpp"
#include <algorithm>
#include <iostream>
#include <string_view>
using atto::CallableParking;
using atto::ParkingEffects;
void require(bool v) {if(!v) throw std::runtime_error("rank test failed");}
ParkingEffects facts(unsigned b){return {bool(b&1),bool(b&2),bool(b&4)};}
unsigned bits(ParkingEffects x){return unsigned(x.explicit_suspend)|unsigned(x.runtime_park)*2|unsigned(x.unresolved)*4;}
unsigned bits(measured::ParkingEffects x){return unsigned(x.explicit_suspend)|unsigned(x.runtime_park)*2|unsigned(x.unresolved)*4;}
std::vector<measured::CallableParking> convert(const std::vector<CallableParking>& nodes){
  std::vector<measured::CallableParking> out;
  for(auto const& n:nodes)out.push_back({{n.direct.explicit_suspend,n.direct.runtime_park,n.direct.unresolved},n.calls});
  return out;
}
int main(){
  std::size_t graphs=0,rows=0,max_pops=0;
  auto verify=[&](const std::vector<CallableParking>& nodes){
    const auto actual=atto::infer_parking(nodes);
    const auto [observed,pops]=measured::infer_parking(convert(nodes));
    require(actual.size()==nodes.size() && observed.size()==nodes.size());
    require(pops>=nodes.size() && pops<=4*nodes.size());
    for(std::size_t i=0;i<nodes.size();++i)require(bits(actual[i])==bits(observed[i]));
    ++graphs; rows+=nodes.size(); max_pops=std::max(max_pops,pops);
  };
  verify({});
  for(unsigned g=0;g<512;++g){
    std::vector<CallableParking> nodes(3);
    for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j)if(g&(1u<<(3*i+j)))nodes[i].calls.push_back(j);
    for(unsigned seed=0;seed<512;++seed){
      for(unsigned i=0;i<3;++i)nodes[i].direct=facts((seed>>(3*i))&7u);
      verify(nodes);
    }
  }
  for(std::size_t n:{1u,2u,3u,16u,64u,1024u}){
    std::vector<CallableParking> nodes(n);
    for(std::size_t i=0;i<n;++i){
      nodes[i].direct=facts(i==n-1?7:0);
      nodes[i].calls.assign(std::min<std::size_t>(1024,16384/n),(i+1)%n);
      if(i==n-1)nodes[i].calls[0]=std::nullopt;
    }
    verify(nodes);
  }
  require(graphs==262151 && rows==787542);
  bool caught=false;
  try{(void)mutant::infer_parking({{{false,false,false},{1}},{{true,true,true},{0}}});}
  catch(const std::runtime_error& e){if(std::string_view(e.what())!="worklist rank exceeded")throw;caught=true;}
  require(caught);
  std::cout<<"FORGE_WORKLIST_RANK_PASS graphs="<<graphs<<" rows="<<rows<<" max_pops="<<max_pops<<" mutation_controls=1\n";
}
'''


def main():
    if len(sys.argv) != 2:
        raise SystemExit('usage: runtime_parking_worklist_rank.py CXX')
    text = SOURCE.read_text()
    with tempfile.TemporaryDirectory() as tmp:
        p = Path(tmp)
        (p / 'measured.hpp').write_text(instrument(text, 'measured'))
        (p / 'mutant.hpp').write_text(instrument(text, 'mutant', True))
        (p / 'probe.cpp').write_text(PROGRAM)
        exe = p / 'probe'
        for flags in (['-O2'], ['-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-fno-pie', '-no-pie']):
            subprocess.run([sys.argv[1], '-std=c++20', '-Wall', '-Wextra', '-Werror',
                            *flags, '-I', str(ROOT), str(p / 'probe.cpp'), '-o', str(exe)], check=True, timeout=120)
            subprocess.run([str(exe)], check=True, timeout=120)


if __name__ == '__main__':
    main()
