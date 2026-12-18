#!/usr/bin/env bash
set -euo pipefail
[[ $# == 1 ]] || exit 2
compiler=$1
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
printf '%s\n' '#include <stdint.h>' 'extern int64_t oresforge_entry(void);' 'int main(void){for(int i=0;i<1000;i++)if(oresforge_entry()!=42)return 1;return 0;}' > "$tmp/host.c"
for name in canonical_formal_two_readers borrow_six_same_owner borrow_swap_same_owner; do
  fixture="$root/fixtures/canonical-formal-forwarding/$name.atto"
  "$compiler" emit-readonly-asm x86_64 "$fixture" > "$tmp/$name.s"
  "$compiler" emit-readonly-asm arm64 "$fixture" > "$tmp/$name.arm.s"
  clang "$tmp/$name.s" "$tmp/host.c" -o "$tmp/guest"
  timeout 10s "$tmp/guest"
  aarch64-linux-gnu-gcc -static "$tmp/$name.arm.s" "$tmp/host.c" -o "$tmp/guest.arm"
  timeout 10s qemu-aarch64 "$tmp/guest.arm"
  echo "FORGE_MULTI_READ_PASS|$name|x86=42|aarch64=42"
done
# Exact forwarding block contents, not substring tests. Six ordered
# arguments need no moves; the 1->2 fanout and permutation are explicit.
block(){ awk '/^\.Lro_1:$/ {found++;active=1;next} active && /^\./ {active=0} active {print} END{if(found!=1)exit 1}' "$1"; }
test "$(block "$tmp/borrow_six_same_owner.s")" = '  jmp .Lro_0'
test "$(block "$tmp/borrow_six_same_owner.arm.s")" = '  b .Lro_0'
test "$(block "$tmp/canonical_formal_two_readers.s")" = "$(printf '%s\n' '  movq %rdi, %rsi' '  jmp .Lro_0')"
test "$(block "$tmp/canonical_formal_two_readers.arm.s")" = "$(printf '%s\n' '  mov x1, x0' '  b .Lro_0')"
grep -Fx '  addq 8(%rsi), %rax' "$tmp/canonical_formal_two_readers.s"
grep -Fx '  ldr x10, [x1, #8]' "$tmp/canonical_formal_two_readers.arm.s"
test "$(block "$tmp/borrow_swap_same_owner.s")" = "$(printf '%s\n' '  pushq %rdi' '  pushq %rsi' '  movq 0(%rsp), %rdi' '  movq 8(%rsp), %rsi' '  addq $16, %rsp' '  jmp .Lro_0')"
test "$(block "$tmp/borrow_swap_same_owner.arm.s")" = "$(printf '%s\n' '  mov x9, x0' '  mov x10, x1' '  mov x0, x10' '  mov x1, x9' '  b .Lro_0')"
src="$root/fixtures/canonical-formal-forwarding/canonical_formal_two_readers.atto"
sed 's/sum(data, data)/sum(data)/' "$src" > "$tmp/arity.atto"
sed 's/sum(data, data)/sum(data, other)/' "$src" > "$tmp/origin.atto"
sed 's/borrow! Data b/borrow! Data a/' "$src" > "$tmp/duplicate.atto"
sed 's/borrow! Data b/borrow! mut Data b/' "$src" > "$tmp/mutable.atto"
sed 's/sum(data, data)/sum(data, borrow! mut data)/' "$src" > "$tmp/escalate.atto"
for name in arity origin duplicate mutable escalate; do
  for arch in x86_64 arm64; do
    rc=0
    timeout 10s "$compiler" emit-readonly-asm "$arch" "$tmp/$name.atto" > "$tmp/bad.s" 2> "$tmp/bad.err" || rc=$?
    test "$rc" = 1
    test ! -s "$tmp/bad.s"
    grep -F 'E_NATIVE_READONLY' "$tmp/bad.err"
  done
done
echo 'PASS Forge bounded multi-reader: 6 guest executions (6000 calls), ordered zero moves, explicit fanout/permutation, 10 reject-before-emission checks'
