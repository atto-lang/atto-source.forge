#!/usr/bin/env bash
set -euo pipefail
[[ $# == 1 ]] || exit 2
compiler=$1
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
for name in canonical_formal_forward_implicit canonical_formal_forward_explicit; do
  fixture="$root/fixtures/canonical-formal-forwarding/$name.atto"
  "$compiler" emit-readonly-asm x86_64 "$fixture" > "$tmp/$name.s"
  "$compiler" emit-readonly-asm arm64 "$fixture" > "$tmp/$name.arm.s"
  grep -Fx '  jmp .Lro_0' "$tmp/$name.s"
  grep -Fx '  b .Lro_0' "$tmp/$name.arm.s"
  grep -Fx '  jo .Lro_overflow' "$tmp/$name.s"
  grep -Fx '  b.vs .Lro_overflow' "$tmp/$name.arm.s"
  printf '%s\n' '#include <stdint.h>' 'extern int64_t oresforge_entry(void);' 'int main(void){for(int i=0;i<1000;i++)if(oresforge_entry()!=42)return 1;return 0;}' > "$tmp/host.c"
  clang "$tmp/$name.s" "$tmp/host.c" -o "$tmp/guest"
  timeout 10s "$tmp/guest"
  clang --target=aarch64-linux-gnu -c "$tmp/$name.arm.s" -o "$tmp/$name.arm.o"
  aarch64-linux-gnu-gcc -static "$tmp/$name.arm.o" "$tmp/host.c" -o "$tmp/guest.arm"
  timeout 10s qemu-aarch64 "$tmp/guest.arm"
  echo "FORGE_CANONICAL_GUEST_PASS|$name|x86_64=42|arm64=QEMU_EXECUTED"
done
cmp "$tmp/canonical_formal_forward_implicit.s" "$tmp/canonical_formal_forward_explicit.s"
cmp "$tmp/canonical_formal_forward_implicit.arm.s" "$tmp/canonical_formal_forward_explicit.arm.s"
src="$root/fixtures/canonical-formal-forwarding/canonical_formal_forward_implicit.atto"
sed 's/process(borrow! data)/process(data)/' "$src" > "$tmp/bare-owner.atto"
sed 's/(Data data)/(borrow! Data data)/g' "$src" > "$tmp/legacy-formal.atto"
sed 's/(Data data)/(borrow ! Data data)/g' "$src" > "$tmp/spaced-bang.atto"
sed 's/(Data data)/(mut Data data)/g' "$src" > "$tmp/mutable-formal.atto"
sed 's/calculate(data)/calculate(borrow! mut data)/' "$src" > "$tmp/mutable-actual.atto"
sed 's/calculate(data)/calculate(other)/' "$src" > "$tmp/unknown-owner.atto"
for kind in bare-owner legacy-formal spaced-bang mutable-formal mutable-actual unknown-owner; do
  rc=0
  timeout 10s "$compiler" emit-readonly-asm x86_64 "$tmp/$kind.atto" > "$tmp/bad.s" 2> "$tmp/bad.err" || rc=$?
  test "$rc" = 1
  test ! -s "$tmp/bad.s"
  grep -F 'E_NATIVE_READONLY' "$tmp/bad.err"
done
sed 's/x = 20/x = 9223372036854775807/' "$src" > "$tmp/overflow.atto"
"$compiler" emit-readonly-asm x86_64 "$tmp/overflow.atto" > "$tmp/overflow.s"
clang "$tmp/overflow.s" "$tmp/host.c" -o "$tmp/overflow"
rc=0
(ulimit -c 0; "$tmp/overflow") || rc=$?
test "$rc" = 132
"$compiler" emit-readonly-asm arm64 "$tmp/overflow.atto" > "$tmp/overflow.arm.s"
aarch64-linux-gnu-gcc -static "$tmp/overflow.arm.s" "$tmp/host.c" -o "$tmp/overflow.arm"
rc=0
(ulimit -c 0; timeout 10s qemu-aarch64 "$tmp/overflow.arm") || rc=$?
test "$rc" = 133
echo 'PASS explicit/implicit forwarding, 2 native and 2 QEMU guests, six admission controls, both overflow traps'
