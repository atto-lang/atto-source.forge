#!/usr/bin/env bash
set -euo pipefail
compiler=$(realpath "$1")
root=$(cd "$(dirname "$0")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
ulimit -c 0
values=0; traps=0; rejects=0
run(){
  local id=$1 expected=$2 body=$3
  printf 'pub fnc main(): int { %s }\n' "$body" > "$work/$id.atto"
  "$compiler" "$work/$id.atto" -o "$work/$id.cpp"
  test -s "$work/$id.cpp"
  for cxx in g++ clang++; do
    for opt in 0 2; do
      "$cxx" -std=c++20 "-O$opt" -I "$root/include" "$work/$id.cpp" -o "$work/guest"
      status=0; "$work/guest" > "$work/out" 2> "$work/err" || status=$?
      if [[ "$expected" == trap ]]; then
        test "$status" = 70; test ! -s "$work/out"; grep -Fxq E_OVERFLOW "$work/err"
        traps=$((traps+1))
      else
        test "$status" = 0; test ! -s "$work/err"; test "$(cat "$work/out")" = "$expected"
        values=$((values+1))
      fi
    done
  done
  echo "FORGE_NESTED_CASE_PASS $id $expected"
}
deny(){
  local id=$1 body=$2
  printf 'pub fnc main(): int { %s }\n' "$body" > "$work/$id.atto"
  if "$compiler" "$work/$id.atto" -o "$work/$id.cpp" > "$work/out" 2> "$work/err"; then exit 1; fi
  test ! -e "$work/$id.cpp"; test -s "$work/err"
  rejects=$((rejects+1))
}
run angle 42 'const offset=2; const f=<int> |int x| -> x+offset; return f(f(38));'
run bullet 42 'const offset=2; const f=int • |int x| -> x+offset; return f(f(18))+f(18);'
run order 42 'const f=<int> |int x,int y| -> x-y; return f(f(50,3),5);'
run computed 42 'const f=<int> |int x| -> x+1; return f(f(4*10));'
run wide 9223372036854775807 'const f=<int> |int x| -> x+1; return f(f(9223372036854775805));'
run inner trap 'const f=<int> |int x| -> x+1; return f(f(9223372036854775807));'
run outer trap 'const f=int • |int x| -> x+1; return f(f(9223372036854775806));'
run canceled trap 'const f=<int> |int x| -> x * -1; return f(f(-9223372036854775808));'
run unused trap 'const f=int • |int x,int y| -> x+1; return f(42,f(9223372036854775807,0));'
deny unknown 'const f=<int> |int x| -> x; return f(other(42));'
deny arity 'const f=<int> |int x| -> x; return f(f());'
deny capture 'const offset=2; const f=<int> |int x| -> x; return f(f(offset));'
deep=$(printf 'f(%.0s' {1..18})42$(printf ')%.0s' {1..18})
deny depth "const f=<int> |int x| -> x; return $deep;"
test "$values" = 20; test "$traps" = 16; test "$rejects" = 4
echo "FORGE_NESTED_SCALAR_PASS values=$values traps=$traps rejects=$rejects"
