"""Measure unchanged Forge production graph, independent DFS and a temporary fault control."""
from pathlib import Path
import subprocess
import tempfile
import sys
ROOT=Path(__file__).resolve().parents[1]
SOURCE=ROOT/'include/atto/runtime_parking_effects.hpp'
def once(s,a,b):
    if s.count(a)!=1: raise RuntimeError('instrumentation anchor changed: '+a)
    return s.replace(a,b)
def instrument(s,name,mutant=False):
    s=once(s,'namespace atto {','namespace '+name+' {')
    s=once(s,'inline std::vector<ParkingEffects> infer_parking(','inline auto infer_parking(')
    s=once(s,'  while(!work.empty()) {','  std::vector<std::size_t> visits(n); std::size_t scans=0;\n  while(!work.empty()) {')
    s=once(s,'auto callee=work.front();work.pop_front();queued[callee]=false;','auto callee=work.front();work.pop_front();queued[callee]=false;\n    if(++visits[callee]>4)throw std::runtime_error("visit bound exceeded");')
    s=once(s,'for(auto caller:reverse[callee]) {','for(auto caller:reverse[callee]) {\n      if(++scans>4*edges)throw std::runtime_error("scan bound exceeded");')
    s=once(s,'  return rows;','  return std::tuple{rows,visits,scans};')
    if mutant: s=once(s,'else reverse[*target].push_back(i);','else for(int repeat=0;repeat<5;++repeat)reverse[*target].push_back(i);')
    return '#include <tuple>\n'+s
def main():
    if len(sys.argv)!=3: raise SystemExit('usage: parking_resource_bound.py GCC CLANG')
    s=SOURCE.read_text()
    with tempfile.TemporaryDirectory() as tmp:
        p=Path(tmp)
        (p/'measured.hpp').write_text(instrument(s,'measured'))
        (p/'mutant.hpp').write_text(instrument(s,'mutant',True))
        for cxx,flags in [(sys.argv[1],['-O2']),(sys.argv[2],['-O1','-g','-fsanitize=address,undefined','-fno-sanitize-recover=all','-fno-pie','-no-pie'])]:
            exe=p/'probe'
            subprocess.run([cxx,'-std=c++20','-Wall','-Wextra','-Werror',*flags,'-I',str(ROOT),'-I',str(p),str(ROOT/'tests/parking_resource_bound.cpp'),'-o',str(exe)],check=True,timeout=120)
            subprocess.run([str(exe)],check=True,timeout=180)
if __name__=='__main__': main()
