#!/usr/bin/env bash
set -euo pipefail
compiler=$(realpath "$1")
inc=$(realpath "$2")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cases=0
run() {
 local id=$1 expected=$2 body=$3
 printf 'pub fnc main(): int { %s }\n' "$body" > "$work/$id.atto"
 "$compiler" --no-verified-frame-v1 "$work/$id.atto" -o "$work/$id-old.cpp"
 "$compiler" --verified-frame-v1 "$work/$id.atto" -o "$work/$id-new.cpp"
 "$compiler" "$work/$id.atto" -o "$work/$id-default.cpp"
 cmp "$work/$id-new.cpp" "$work/$id-default.cpp"
 grep -Eq 'alignas\(8\) atto::forge::i64 frame\[[1-9][0-9]*\]' "$work/$id-new.cpp"
 for opt in 0 2; do
  for mode in old new; do
   "${CXX:-g++}" -std=c++20 -O"$opt" -I "$inc" "$work/$id-$mode.cpp" -o "$work/$id-$mode"
   status=0
   "$work/$id-$mode" > "$work/$id-$mode.out" 2> "$work/$id-$mode.err" || status=$?
   if [[ "$expected" == trap ]]; then
    test "$status" = 70; test ! -s "$work/$id-$mode.out"; grep -Fxq E_OVERFLOW "$work/$id-$mode.err"
   else
    test "$status" = 0; test ! -s "$work/$id-$mode.err"; cmp "$work/$id-$mode.out" <(printf '%s\n' "$expected")
   fi
  done
  cmp "$work/$id-old.out" "$work/$id-new.out"; cmp "$work/$id-old.err" "$work/$id-new.err"
  cases=$((cases+1))
 done
}
run angle 42 'const offset = 2; const f = <int> |int x| -> x+offset; return f(f(38));'
run bullet 42 'const offset = 2; const f = int • |int x| -> x+offset; return f(f(38));'
run order 42 'const f = <int> |int x,int y| -> x-y; return f(f(50,3),5);'
run wide 9223372036854775807 'const f = int • |int x| -> x+1; return f(9223372036854775806);'
run minimum -9223372036854775808 'const f = <int> |int x| -> x; return f(-9223372036854775808);'
run inner trap 'const f = <int> |int x| -> x+1; return f(f(9223372036854775807));'
run outer trap 'const f = int • |int x| -> x+1; return f(f(9223372036854775806));'
run unused trap 'const f = <int> |int x,int y| -> x; return f(42,9223372036854775807+1);'
run canceled trap 'const f = int • |int x| -> x * -1; return f(f(-9223372036854775808));'
run shadow 42 'const x = 99; const f = <int> |int x| -> x+2; return f(40);'
# Explicit slot reuse is visible in generated C++, not an assertion about
# optimizer-selected machine stack bytes.
grep -Fq 'frame[1]' "$work/angle-new.cpp"
old_count=$(grep -cE ' (v[0-9]+)(\{| =)' "$work/angle-old.cpp")
new_count=$(sed -nE 's/.*i64 frame\[([0-9]+)\].*/\1/p' "$work/angle-new.cpp")
test "$new_count" -lt "$old_count"
printf 'pub fnc main(): int { return Integer.div_trunc(42, 2); }\n' > "$work/unsupported.atto"
if "$compiler" --verified-frame-v1 "$work/unsupported.atto" -o "$work/unsupported.cpp"; then exit 1; fi
test ! -e "$work/unsupported.cpp"
"$compiler" "$work/unsupported.atto" -o "$work/default-fallback.cpp"
"$compiler" --no-verified-frame-v1 "$work/unsupported.atto" -o "$work/disabled-fallback.cpp"
cmp "$work/default-fallback.cpp" "$work/disabled-fallback.cpp"
printf 'pub fnc main(): int { return 40+2; }\n' > "$work/ordinary.atto"
"$compiler" "$work/ordinary.atto" -o "$work/default-ordinary.cpp"
"$compiler" --no-verified-frame-v1 "$work/ordinary.atto" -o "$work/disabled-ordinary.cpp"
cmp "$work/default-ordinary.cpp" "$work/disabled-ordinary.cpp"
test "$cases" = 20
echo "FORGE_VERIFIED_FRAME_PASS comparisons=$cases executions=40 old_slots=$old_count new_slots=$new_count rejected=1"
