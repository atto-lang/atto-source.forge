#!/usr/bin/env bash
set -euo pipefail
test "$(git hash-object --no-filters tests/fixtures/time-index-guest-v1/kernels.atto)" = "7bacc0c0bfa3667dde8c073067cd9400cbb340c8"
test "$(git hash-object --no-filters tests/fixtures/time-index-guest-v1/main-suffix.atto)" = "dcd95c1032fc3fe54feb5d5e618af100411bf989"
work="$(mktemp -d)"
trap 'rm -rf -- "$work"' EXIT
cat tests/fixtures/time-index-guest-v1/kernels.atto tests/fixtures/time-index-guest-v1/main-suffix.atto > "$work/guest.atto"
cmake -S . -B "$work/build" -DBUILD_TESTING=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build "$work/build" --target oresforge --parallel 2
"$work/build/oresforge" emit-call-asm x86_64 "$work/guest.atto" > "$work/guest.s"
test -s "$work/guest.s"
cat > "$work/driver.c" <<'C'
#include <stdint.h>
struct outcome { int64_t value; uint64_t tag,effect; };
extern void oresforge_entry_effect(struct outcome*);
int main(void) {
  struct outcome o={0,1,1};
  oresforge_entry_effect(&o);
  return o.value!=42 || o.tag || o.effect;
}
C
cc -c "$work/guest.s" -o "$work/guest.o"
test -z "$(nm -u "$work/guest.o")"
for opt in 0 2; do
  cc -std=c11 -O"$opt" "$work/driver.c" "$work/guest.o" -o "$work/guest-$opt"
  timeout 20 "$work/guest-$opt"
done
echo 'ATTO_TIME_INDEX_GUEST_PASS cases=32 backend=forge-native'
