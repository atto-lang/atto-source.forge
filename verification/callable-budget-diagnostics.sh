#!/usr/bin/env bash
set -euo pipefail
compiler="$(realpath "$1")"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
node - "$work" <<'NODE'
const fs=require('node:fs'), d=process.argv[2];
function tree(n) {
  if(n===1)return '1';
  const left=Math.floor(n/2);
  return '('+tree(left)+' + '+tree(n-left)+')';
}
fs.writeFileSync(d+'/function.atto','pub fnc main(): int { return '+tree(129)+'; }\n');
let unit='';
for(let i=0;i<17;i++)unit+='fnc helper_'+i+'(): int { return '+tree(128)+'; }\n';
fs.writeFileSync(d+'/unit.atto',unit+'pub fnc main(): int { return helper_0(); }\n');
fs.writeFileSync(d+'/valid.atto','pub fnc main(): int { return '+tree(128)+'; }\n');
NODE
for kind in function unit; do
  status=0
  "$compiler" emit-call-asm x86_64 "$work/$kind.atto" >"$work/$kind.s" 2>"$work/$kind.err" || status=$?
  test "$status" = 1
  test ! -s "$work/$kind.s"
  cat "$work/$kind.err"
  if test "$kind" = function; then
    grep -F 'callable AST node budget exceeded: function limit=256 function=main at byte ' "$work/$kind.err"
  else
    grep -F 'callable AST node budget exceeded: unit limit=4096 function=helper_16 at byte ' "$work/$kind.err"
  fi
done
"$compiler" emit-call-asm x86_64 "$work/valid.atto" >"$work/valid.s"
cat >"$work/driver.cpp" <<'CPP'
#include <cstdint>
extern "C" std::int64_t oresforge_entry();
int main(){return oresforge_entry()==128?0:1;}
CPP
c++ -std=c++20 -O2 "$work/driver.cpp" "$work/valid.s" -o "$work/valid"
"$work/valid"
echo FORGE_BUDGET_DIAGNOSTIC_PASS
