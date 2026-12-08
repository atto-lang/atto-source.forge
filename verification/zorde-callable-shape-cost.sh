#!/usr/bin/env bash
set -euo pipefail
compiler="$(realpath "$1")"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
node - "$work" <<'NODE'
const fs=require('node:fs'), d=process.argv[2];
const helpers=[
 'fnc preflight(int a,int b,int p,int n,int cap): int { return 0; }',
 'fnc step(int state,int byte): int { return state + 1; }',
 'fnc increment(int state): int { return 1; }',
 'fnc ascii(int p,int byte): bool { return true; }',
 'fnc finish(int min,int max,int n,int state,bool ok): int { if ok then return n; fi return -1; }'
].join('\n');
for(let n=0;n<=33;n++){
 const lines=[helpers,'pub fnc main(): int {','const pre = preflight(0,33,0,'+n+',65536);','if pre != 0 then return pre; fi','const state0 = 0;'];
 const terms=['0'],ascii=['true'];
 for(let i=1;i<=n;i++){
   lines.push('const state'+i+' = step(state'+(i-1)+',65);');
   terms.push('increment(state'+i+')');ascii.push('ascii(0,65)');
 }
 lines.push('return finish(0,33,'+terms.join(' + ')+',state'+n+','+ascii.join(' && ')+');','}');
 fs.writeFileSync(d+'/case-'+n+'.atto',lines.join('\n')+'\n');
}
NODE
cat >"$work/driver.cpp" <<'CPP'
#include <cstdint>
#include <cstdlib>
extern "C" std::int64_t oresforge_entry();
int main(int argc,char** argv){return argc==2 && oresforge_entry()==std::strtoll(argv[1],nullptr,10)?0:1;}
CPP
passed=0
denied=0
for n in $(seq 0 33); do
  status=0
  "$compiler" emit-call-asm x86_64 "$work/case-$n.atto" >"$work/case-$n.s" 2>"$work/case-$n.err" || status=$?
  parsed=$((17+10*n))
  lowered=$((20+11*n))
  if test "$lowered" -le 256; then
    test "$status" = 0
    c++ -std=c++20 -O2 "$work/driver.cpp" "$work/case-$n.s" -o "$work/case-$n.exe"
    "$work/case-$n.exe" "$n"
    passed=$((passed+1))
  else
    test "$status" = 1
    test ! -s "$work/case-$n.s"
    grep -F 'callable AST node budget exceeded: function limit=256 function=main' "$work/case-$n.err"
    denied=$((denied+1))
  fi
  echo "ZORDE_SHAPE_COST n=$n parsed=$parsed lowered=$lowered status=$status"
done
test "$passed" = 22
test "$denied" = 12
echo "ZORDE_SHAPE_COST_PASS native=$passed denied=$denied"
