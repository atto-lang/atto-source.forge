#!/usr/bin/env bash
set -euo pipefail
ulimit -c 0
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
g++ -std=c++20 -O2 -Wall -Wextra -Wconversion -Werror -I. compiler/ir.cpp codegen/native.cpp tests/checked_fold_native_v1.cpp -o "$work/generate"
"$work/generate" "$work"
cat > "$work/driver.cpp" <<'CPP'
#include <charconv>
#include <cstdint>
#include <iostream>
#include <string_view>
extern "C" std::int64_t oresforge_entry(std::int64_t);
int main(int argc,char** argv){
  if(argc!=2)return 2;
  std::string_view s(argv[1]);std::int64_t n{};
  auto r=std::from_chars(s.data(),s.data()+s.size(),n);
  if(r.ec!=std::errc{}||r.ptr!=s.data()+s.size())return 3;
  std::cout<<oresforge_entry(n)<<'\n';
}
CPP
for i in 0 1 2 3 4; do
  for mode in base fold; do
    g++ -std=c++20 -O2 "$work/driver.cpp" "$work/$i-$mode.s" -o "$work/$i-$mode"
  done
done
cases=0
check(){
  local i="$1" input="$2" expected="$3" status="$4"
  for mode in base fold; do
    local actual=0
    "$work/$i-$mode" "$input" >"$work/out" 2>"$work/err" || actual=$?
    test "$actual" = "$status"
    if [[ "$status" == 0 ]]; then test "$(cat "$work/out")" = "$expected"; else test ! -s "$work/out"; fi
    cases=$((cases+1))
  done
}
check 0 0 42 0
check 0 -43 -1 0
check 0 9223372036854775765 9223372036854775807 0
check 0 9223372036854775766 '' 132
check 1 42 '' 132
check 2 42 '' 132
check 3 2 84 0
check 3 -2 -84 0
check 3 9223372036854775807 '' 132
check 4 -9223372036854775804 -9223372036854775808 0
check 4 -9223372036854775805 '' 132
echo "NATIVE_FOLD_PASS executions=$cases"
