#!/usr/bin/env bash
set -euo pipefail
root="$PWD"
compiler="$(realpath "$1")"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
count=0
while IFS='|' read -r expression expected; do
  printf 'pub fnc main(): int { return %s; }\n' "$expression" > "$work/main.atto"
  rm -f "$work/guest.cpp" "$work/guest.cpp.part"
  "$compiler" "$work/main.atto" -o "$work/guest.cpp"
  test -s "$work/guest.cpp"
  for opt in 0 2; do
    c++ -std=c++20 -Wall -Wextra -Werror "-O$opt" "-I$root/include" "$work/guest.cpp" -o "$work/guest"
    timeout 15s "$work/guest" > "$work/result" 2> "$work/error"
    test ! -s "$work/error"
    printf '%s\n' "$expected" | diff - "$work/result"
    count=$((count+1))
  done
done <<'CASES'
1 * 4 + 3 * -4 + 2 * 2|-4
2 * 2 + 1 * 4 + 3 * -4|-4
16 * 32767 + 16 * 32767 + 16 * 32767|1572816
16 * -32767 + 16 * -32767 + 16 * -32767|-1572816
1 + 3 + 2|6
CASES
test "$count" -eq 10
echo "FEDERATED_SCALAR_FORGE_EXECUTED=$count"
