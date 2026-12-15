#!/usr/bin/env bash
set -euo pipefail
compiler="$1"
dto="$2"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
python3 "$dto/reference/dto_wire_byte_guests.py" "$dto/fixtures/dto-wire-v1.tsv" "$tmp/guests"
cat > "$tmp/driver.c" <<'C'
#include <stdint.h>
#include <inttypes.h>
#include <stdio.h>
struct outcome { int64_t value; uint64_t tag,effect; };
extern void oresforge_entry_effect(struct outcome*,int64_t,int64_t,int64_t,int64_t);
int main(void) {
    int64_t a,b,expected;
    uint64_t effect;
    unsigned count=0;
    while(scanf("%" SCNd64 " %" SCNd64 " %" SCNd64 " %" SCNu64,&a,&b,&expected,&effect)==4) {
        struct outcome out={-1,1,1};
        oresforge_entry_effect(&out,a,b,0,0);
        if(out.value!=expected || out.tag!=0 || out.effect!=effect) {
            fprintf(stderr,"mismatch: a=%" PRId64 " b=%" PRId64 " value=%" PRId64 " effect=%" PRIu64 "\n",a,b,out.value,out.effect);
            return 1;
        }
        ++count;
    }
    if(!feof(stdin) || count==0) return 2;
    printf("FORGE_SHIFT_EXECUTED %u\n",count);
}
C
build() {
    "$compiler" emit-call-asm x86_64 "$1" > "$tmp/guest.s"
    cc -c "$tmp/guest.s" -o "$tmp/guest.o"
    test -z "$(nm -u "$tmp/guest.o")"
    cc -std=c11 -O2 "$tmp/driver.c" "$tmp/guest.o" -o "$tmp/guest"
}
count=0
declare -A seen=()
while IFS=$'\t' read -r name expected; do
    [[ "$name" =~ ^[a-z0-9_-]+\.atto$ && "$expected" =~ ^[0-9]+$ ]]
    [[ -z "${seen[$name]+present}" && -f "$tmp/guests/$name" ]]
    seen[$name]=1
    build "$tmp/guests/$name"
    test "$(printf '0 0 %s 0\n' "$expected" | "$tmp/guest")" = 'FORGE_SHIFT_EXECUTED 1'
    echo "DTO_FORGE_BYTE $name PASS $expected"
    count=$((count+1))
done < "$tmp/guests/manifest.tsv"
test "$count" -eq 84
for guest in "$tmp/guests"/*.atto; do
    [[ -n "${seen[${guest##*/}]+present}" ]]
done
for op in '<<<' '>>>' ashr; do
    printf 'pub fnc main(int n, int k): int { return n %s k; }\n' "$op" > "$tmp/shift.atto"
    build "$tmp/shift.atto"
    python3 - "$op" > "$tmp/rows" <<'PY'
import sys
op=sys.argv[1]
mask=(1<<64)-1
def signed(x):
    x &= mask
    return x if x < 1<<63 else x-(1<<64)
values=[-(1<<63),-256,-214,-1,0,1,42,127,255,1<<32,(1<<63)-1]
for n in values:
    for k in range(64):
        expected=signed(n<<k) if op=='<<<' else signed((n&mask)>>k) if op=='>>>' else n>>k
        print(n,k,expected,0)
    for k in [-9223372036854775808,-1,64,65,9223372036854775807]:
        print(n,k,0,65539)
PY
    test "$(wc -l < "$tmp/rows")" -eq 759
    test "$("$tmp/guest" < "$tmp/rows")" = 'FORGE_SHIFT_EXECUTED 759'
    echo "FORGE_SHIFT_MATRIX $op 759 PASS"
done
for source in \
    'pub fnc main(): int { return true >>> 1; }' \
    'pub fnc main(): int { return 1 ashr false; }' \
    'pub fnc main(): int { return 1 >> 1; }' \
    'pub fnc main(): int { return 1 > > > 1; }' \
    'pub fnc main(): int { return 1 << 2; }' \
    'pub fnc main(): int { return 1 >>> 1.0; }' \
    'pub fnc main(): int { return 1 >>>> 2; }'; do
    printf '%s\n' "$source" > "$tmp/reject.atto"
    if "$compiler" emit-call-asm x86_64 "$tmp/reject.atto" > "$tmp/reject.s" 2> "$tmp/reject.err"; then
        echo "unexpected admission: $source" >&2; exit 1
    fi
    test -s "$tmp/reject.err"
    test ! -s "$tmp/reject.s"
done
echo 'DTO_FORGE_SHIFT_PASS bytes=84 matrix=2277 denials=7'
