#!/usr/bin/env bash
set -euo pipefail
cxx="${CXX:-c++}"
"$cxx" --version
probe="$(realpath "$1")"
original="$(realpath "$2")"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
test "$(sha256sum "$original/positive.atto" | cut -d' ' -f1)" = 594ffafa8a3bc23d5d280d008c7b7d0c73b3dc58f6d6b55b024bcad5da6dcccb
test "$(sha256sum "$original/negative-control.atto" | cut -d' ' -f1)" = 3fda8d78bc9ca272fd461b8a15c98ee0dc5a17d9c3b5af8178a3e8cda5fe5895
node - "$original/positive.atto" "$work" <<'NODE'
const fs=require('node:fs');
const source=fs.readFileSync(process.argv[2],'utf8'), dir=process.argv[3];
const first=source.indexOf('fnc case_0()'), main=source.indexOf('pub fnc main()');
if(first<0||main<=first)throw Error('fixture shape');
const prefix=source.slice(0,first);
const checks=source.slice(main).split('\n').filter(x=>x.startsWith('  if '));
if(checks.length!==47)throw Error('check count');
for(let i=0;i<47;i++){
 let body='';
 if(i<40){
   const begin=source.indexOf('fnc case_'+i+'()',first);
   const end=i===39?main:source.indexOf('fnc case_'+(i+1)+'()',begin);
   if(begin<first||end<=begin)throw Error('case boundary');
   body=source.slice(begin,end);
 }
 fs.writeFileSync(dir+'/case-'+i+'.atto',prefix+body+'pub fnc main() -> int {\n'+checks[i]+'\n  return 0;\n}\n');
}
NODE
cat >"$work/driver.cpp" <<'CPP'
#include <cstdint>
#include <cstdlib>
struct Outcome{std::int64_t value;std::uint64_t tag,effect;};
extern "C" void oresforge_entry_effect(Outcome*);
int main(int argc,char** argv){Outcome o{};oresforge_entry_effect(&o);return argc==2&&o.value==std::strtoll(argv[1],nullptr,10)&&o.tag==0&&o.effect==0?0:1;}
CPP
for profile in legacy compact; do
  passed=0
  denied=0
  for n in $(seq 0 46) positive negative-control; do
    input="$work/case-$n.atto"
    expected=0
    if test "$n" = positive || test "$n" = negative-control; then
      input="$original/$n.atto"
      if test "$n" = negative-control; then expected=1; fi
    fi
    base="$work/$profile-$n"
    status=0
    "$probe" "$profile" "$input" "$base.s" >"$base.log" 2>"$base.err" || status=$?
    if test "$status" = 0; then
      grep -E "^GUEST_OUTCOME $expected 0 0 [0-9]+$" "$base.log"
      "$cxx" -std=c++20 -O2 -Wall -Wextra -Werror "$work/driver.cpp" "$base.s" -o "$base.exe"
      "$base.exe" "$expected"
      echo "GUEST_NATIVE_PASS profile=$profile case=$n"
      if test "$n" != positive && test "$n" != negative-control; then passed=$((passed+1)); fi
      grep '^FUNCTION_NODES case_' "$base.log" || :
    else
      test "$status" = 1
      test ! -e "$base.s"
      grep -F 'GUEST_DENIED callable AST node budget exceeded:' "$base.err"
      echo "GUEST_BUDGET_DENIED profile=$profile case=$n"
      if test "$n" != positive && test "$n" != negative-control; then denied=$((denied+1)); fi
    fi
  done
  test "$((passed+denied))" = 47
  echo "GUEST_SHARDED_INVENTORY profile=$profile native=$passed denied=$denied"
done
# The experiment is not permitted to regress any legacy admitted fixture.
for n in $(seq 0 46) positive negative-control; do
  if test -e "$work/legacy-$n.exe"; then test -e "$work/compact-$n.exe"; fi
  if test -e "$work/legacy-$n.exe" && test -e "$work/compact-$n.exe"; then
    a="$(awk '/^GUEST_OUTCOME /{print $5}' "$work/legacy-$n.log")"
    b="$(awk '/^GUEST_OUTCOME /{print $5}' "$work/compact-$n.log")"
    test "$b" -le "$a"
    echo "GUEST_NODE_DELTA case=$n legacy=$a compact=$b"
  fi
done
echo ORIGINAL_COMPACT_INVENTORY_COMPLETE
