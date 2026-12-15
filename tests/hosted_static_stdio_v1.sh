#!/usr/bin/env bash
set -euo pipefail
forge="$1"; cxx="$2"
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
cat > "$work/guest.atto" <<'ATTO'
pub fnc main(): int {
  stdio.print("a",42,true);
  stdio.println("a",42,true);
  stdio.log("a",42,true);
  stdio.print();
  stdio.println();
  stdio.log();
  stdio.log("a","","b");
  stdio.print("\u0000","é","😀");
  stdio.log(-9223372036854775808,9223372036854775807);
  return 42;
}
ATTO
cat > "$work/provider.cpp" <<'CPP'
#include <cstddef>
#include <cstdio>
#include <cstdlib>
extern "C" int atto_host_stdout_record(const unsigned char* p,std::size_t n){
  static unsigned calls=0;
  if(!n)return 1;
  if(std::getenv("FAIL_SECOND")&&++calls==2)return 1;
  return std::fwrite(p,1,n,stdout)==n?0:1;
}
CPP
"$forge" --hosted-static-stdio-v1 "$work/guest.atto" -o "$work/guest.cpp"
"$forge" --hosted-static-stdio-v1 "$work/guest.atto" -o "$work/again.cpp"
cmp "$work/guest.cpp" "$work/again.cpp"
printf 'a42truea42true\na 42 true\n\n\na  b\n\0é😀-9223372036854775808 9223372036854775807\n' > "$work/expected"
for opt in 0 2; do
  "$cxx" -std=c++20 -Wall -Wextra -Werror -pedantic -O"$opt" "$work/guest.cpp" "$work/provider.cpp" -o "$work/guest"
  set +e
  "$work/guest" > "$work/out"; status=$?
  FAIL_SECOND=1 "$work/guest" > "$work/failure"; failed=$?
  set -e
  test "$status" = 42; test "$failed" = 74
  cmp "$work/out" "$work/expected"
  printf a42true > "$work/prefix"; cmp "$work/prefix" "$work/failure"
  echo "PASS actual hosted Forge native guest O$opt and sink failure"
done
if "$cxx" -std=c++20 "$work/guest.cpp" -o "$work/no-provider" 2>/dev/null; then
  echo 'missing capability provider linked' >&2; exit 1
fi
for body in 'stdio.log(1+2);' 'stdio.log(9223372036854775808);' 'stdio.log("a",);' 'stdio.log("\q");' 'stdio.out.write("a");' 'let int stdio=0;stdio.log("a");'; do
  printf 'pub fnc main(): int { %s return 42; }\n' "$body" > "$work/bad.atto"
  printf sentinel > "$work/bad.cpp"
  if "$forge" --hosted-static-stdio-v1 "$work/bad.atto" -o "$work/bad.cpp"; then exit 1; fi
  test "$(cat "$work/bad.cpp")" = sentinel
done
if "$forge" "$work/guest.atto" -o "$work/legacy.cpp"; then exit 1; fi
test ! -e "$work/legacy.cpp"
echo 'PASS missing host capability and seven source negatives'
