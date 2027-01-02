#!/usr/bin/env bash
set -euo pipefail
test "$(git hash-object tests/fixtures/philox-cursor-normal.atto)" = 5442c7c82ed8b48eef6958d34babb7f0f3a8a19e
test "$(git hash-object tests/fixtures/philox-cursor-carry.atto)" = 7f2d92ff1257950eb708166e53c4d842a9e05401
test "$(git hash-object tests/fixtures/philox-cursor-terminal.atto)" = 3e58b54643067488f6ad1281a43d6ed86060867a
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
