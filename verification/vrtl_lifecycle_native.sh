#!/usr/bin/env bash
set -euo pipefail
compiler="$1"
cxx="$2"
fixture="$3"
work="$(mktemp -d)"
trap 'rm -rf -- "$work"' EXIT
test "$(git hash-object "$fixture")" = "b2e900250142f1d2b0a05d503427c1da5e1d5aec"
cat > "$work/driver.cpp" <<'CPP'
#include <cstdint>
#include <iostream>
extern "C" std::int64_t oresforge_entry();
int main() { std::cout << oresforge_entry() << '\n'; }
CPP
run_guest() {
  local name="$1"
  "$compiler" emit-call-asm x86_64 "$work/$name.atto" > "$work/$name.s"
  test -s "$work/$name.s"
  "$compiler" emit-call-asm x86_64 "$work/$name.atto" > "$work/$name.repeat.s"
  cmp "$work/$name.s" "$work/$name.repeat.s"
  "$cxx" -x assembler "$work/$name.s" -x c++ "$work/driver.cpp" -o "$work/$name"
  (ulimit -s 256; timeout 10 "$work/$name") > "$work/stdout" 2> "$work/stderr"
  printf '42\n' > "$work/expected"
  cmp "$work/expected" "$work/stdout"
  test ! -s "$work/stderr"
  echo "VRTL_NATIVE_GUEST name=$name result=42"
}
cat "$fixture" > "$work/fixture.atto"
printf '\npub fnc main(): int { return lifecycle_fixture(); }\n' >> "$work/fixture.atto"
run_guest fixture
cat "$fixture" > "$work/matrix.atto"
printf '\npub fnc main(): int {\n' >> "$work/matrix.atto"
count=0
for state in -1 0 1 2 3 4; do
  for event in -1 0 1 2 3 4; do
    expected=0
    case "$state:$event" in
      1:1) expected=2;;
      1:3|2:2|2:3) expected=3;;
    esac
    count=$((count+1))
    printf '  if lifecycle_transition(%s, %s) neq %s then return %s; fi\n' "$state" "$event" "$expected" "$count" >> "$work/matrix.atto"
  done
done
printf 'return 42; }\n' >> "$work/matrix.atto"
test "$count" = 36
run_guest matrix
echo "VRTL_NATIVE_LIFECYCLE fixture_checks=13 matrix_cases=$count failures=0"
