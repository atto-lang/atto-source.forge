#!/usr/bin/env bash
set -euo pipefail
test "$(git hash-object tests/fixtures/philox-cursor-normal.atto)" = 70a92c497bb09d39cd9127371ba62c7257d5f290
test "$(git hash-object tests/fixtures/philox-cursor-carry.atto)" = 3b9c79ac74a3253d364edc9ad0440cc47170c1ff
test "$(git hash-object tests/fixtures/philox-cursor-terminal.atto)" = 0dbc72ee818c6dee0d2e317a79310f388738f562
work="$(mktemp -d "${RUNNER_TEMP:-/tmp}/philox-cursor.XXXXXXXX")"
trap 'rm -rf -- "$work"' EXIT
cmake -S . -B "$work/build" -DBUILD_TESTING=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build "$work/build" --target oresforge --parallel 2
cat > "$work/driver.c" <<'EOF'
#include <stdint.h>
struct outcome { int64_t value; uint64_t tag,effect; };
extern void oresforge_entry_effect(struct outcome*);
int main(void) {
  struct outcome o={0,1,1};
  oresforge_entry_effect(&o);
  return o.value!=42 || o.tag || o.effect;
}
EOF
for scenario in normal carry terminal; do
  "$work/build/oresforge" emit-call-asm x86_64 "$PWD/tests/fixtures/philox-cursor-$scenario.atto" > "$work/$scenario.s"
  test -s "$work/$scenario.s"
  cc -c "$work/$scenario.s" -o "$work/$scenario.o"
  test -z "$(nm -u "$work/$scenario.o")"
  for opt in 0 2; do
    cc -std=c11 "-O$opt" "$work/driver.c" "$work/$scenario.o" -o "$work/$scenario-O$opt"
    timeout 30s "$work/$scenario-O$opt"
    echo "PHILOX_SCALAR_CURSOR_PASS scenario=$scenario driver-O$opt"
  done
done
git diff --exit-code HEAD --
echo PHILOX_SCALAR_CURSOR_ALL_PASS words=23 sequences=3
