#!/usr/bin/env bash
# The input fixture checkout must be the public, pinned conformance revision.
set -euo pipefail
compiler=$(realpath "$1")
fixtures=$(realpath "$2")
oracle=$(realpath "$(dirname "$0")/check_typed_recovery_native_v1.py")
test "$(git -C "$fixtures" rev-parse HEAD)" = 9b092f4281961405e9e1a872f73b35101ca471c8
test "$(git -C "$fixtures" rev-parse HEAD^{tree})" = 8aa11452d3605f98fa9153cb20237f71034b8357
cd "$fixtures"
test "$(git hash-object expected.tsv)" = 83ee26c95723a519f9d4a1a2e6c7cd779624da8d
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
# The pinned corpus predates the int-division decision (2026-12-31) and spells
# its one whole-number division `(inner(a,b)+c)/d`. Keep the corpus exact and
# translate that single line into a private copy; any other shape fails here.
adapt() {
    test "$(grep -Fc 'return (inner(a,b)+c)/d;' "$1")" -eq 1
    sed 's|return (inner(a,b)+c)/d;|return Integer.div_trunc(inner(a,b)+c,d);|' "$1" > "$2"
    test "$(diff "$1" "$2" | grep -c '^>')" -eq 1
}
cat > host.c <<'EOF'
#include <stdint.h>
#include <inttypes.h>
#include <stdio.h>
extern int32_t oreslang_scalar_entry(int64_t,int64_t,int64_t,int64_t,int64_t*);
int main(void) {
    const int64_t sentinels[] = {INT64_MIN, INT64_C(0x123456789abcdef), INT64_MAX};
    int64_t result = 0;
    int32_t previous = -1;
    for (unsigned i=0;i<3;i++) {
        int64_t out=sentinels[i];
        int32_t status=oreslang_scalar_entry(0,0,0,0,&out);
        if (status != 0 && (status!=2 || out!=sentinels[i])) return 100;
        if (i && (previous!=status || (status==0 && result!=out))) return 101;
        previous=status; result=out;
    }
    if(previous) return 2;
    printf("%" PRId64 "\n",result);
    return 0;
}
EOF
count=0
while IFS=$'\t' read -r name category expected; do
    if [ "$name" = case ]; then continue; fi
    adapt "$fixtures/$name.atto" "$name.atto"
    timeout 30 "$compiler" --typed-overflow-recovery-v1 "$name.atto" > "$name.s" 2> compiler.stderr
    test ! -s compiler.stderr
    test -s "$name.s"
    timeout 30 "$compiler" --typed-overflow-recovery-v1 "$name.atto" > repeat.s
    cmp "$name.s" repeat.s
    for opt in 0 2; do
        clang -c "$name.s" -o guest.o
        test -z "$(nm -u guest.o)"
        clang -std=c11 -Wall -Wextra -Werror -O"$opt" host.c guest.o -o guest
        status=0
        timeout 20 ./guest > stdout 2> stderr || status=$?
        test ! -s stderr
        if [ "$category" = ok ]; then
            test "$status" -eq 0
            printf '%s\n' "$expected" > expected.txt
            cmp expected.txt stdout
        else
            test "$category" = divide-zero
            test "$status" -eq 2
            test ! -s stdout
        fi
        sha256sum "$fixtures/$name.atto" "$name.atto" "$name.s" guest.o
        echo "FORGE_SHARED_RECOVERY_CASE $name O$opt category=$category status=$status calls=3"
        count=$((count+3))
    done
done < "$fixtures/expected.tsv"
test "$count" -eq 60
handler='}catch(err){if err is type ArithmeticOverflowError{return 73;}else{throw err;}}finally{} }'
printf 'pub fnc main():int{try{return true;%s\n' "$handler" > bad-type.atto
printf 'pub fnc main():int{try{return missing(1);%s\n' "$handler" > bad-callee.atto
printf 'fnc f(int a):int{return f(a);}\npub fnc main():int{try{return f(1);%s\n' "$handler" > bad-recursion.atto
printf 'pub fnc main():int{try{return 9223372036854775808;%s\n' "$handler" > bad-literal.atto
printf '%s\n' 'pub fnc main():int{try{return 1+2;}catch(e){if wrong is type ArithmeticOverflowError{return 73;}else{throw err;}}finally{}}' > bad-binding.atto
printf '%s\n' 'pub fnc main():int{try{return 1+2;}catch(e){if e is type Error{return 73;}else{throw err;}}finally{}}' > bad-category.atto
printf '%s\n' 'pub fnc main():int{try{return 1+2;}catch(e){if e is type ArithmeticOverflowError{return 73;}else{throw e;}}finally{return 0;}}' > bad-cleanup.atto
printf 'pub fnc main(int a,int b,int c,int d,int e):int{try{return a+1;%s\n' "$handler" > bad-entry.atto
printf 'pub fnc main():int{try{return 1+2;%s trailing\n' "$handler" > bad-trailing.atto
printf '%s\n' 'pub fnc main():int{try{return Integer.div_trunc(1,0);}catch(e){if e is type ArithmeticOverflowError{return 73;}else{return 99;}fi}finally{}}' > bad-unmatched-return.atto
printf '%s\n' 'pub fnc main():int{try{return Integer.div_trunc(1,0);}catch(e){if e is type ArithmeticOverflowError{return 73;}else{throw other;}}finally{}}' > bad-rethrow-binding.atto
for source in bad-*.atto; do
    status=0
    timeout 30 "$compiler" --typed-overflow-recovery-v1 "$source" > denied.s 2> denial || status=$?
    test "$status" -eq 2
    test ! -s denied.s
    grep -E '^E_TYPED_OVERFLOW_V1:' denial
    echo "FORGE_TYPED_RECOVERY_NEGATIVE_PASS $source"
done
# `/` on two integers gives a double: the unadapted spelling must be refused.
status=0
timeout 30 "$compiler" --typed-overflow-recovery-v1 "$fixtures/normal.atto" > denied.s 2> denial || status=$?
test "$status" -eq 2
test ! -s denied.s
grep -E '^E_INT_DIVISION:' denial
echo "FORGE_SHARED_RECOVERY_NATIVE_PASS calls=$count invalid=11"

# Dynamic profile: actual native shared object and the shared source fixture.
test "$(git hash-object "$fixtures/nested.atto")" = b92d2d68301b6a492fbde9bcd9d902f2b43dc493
test "$(git hash-object "$fixtures/check_wasm.mjs")" = bf35d54310f5a05f0e175fb7ebc5197c2c6d66a2
adapt "$fixtures/nested.atto" nested.atto
"$compiler" --typed-overflow-recovery-v1 nested.atto > nested.s
"$compiler" --typed-overflow-recovery-v1 nested.atto > repeat.s
cmp nested.s repeat.s
clang -c nested.s -o nested.o
test -z "$(nm -u nested.o)"
clang -shared -fPIC nested.o -o nested.so
# The independent native oracle uses Python arbitrary-precision integers.
python3 "$oracle" "$PWD/nested.so"
