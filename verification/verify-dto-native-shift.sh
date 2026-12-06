#!/usr/bin/env bash
set -euo pipefail
compiler="$(realpath "$1")"
root="$(cd "$(dirname "$0")/.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
mode=0
for op in '>>>' ashr '<<<'; do
  printf 'pub fnc main(int n, int k): int { return n %s k; }\n' "$op" > "$tmp/shift.atto"
  "$compiler" emit-call-asm x86_64 "$tmp/shift.atto" > "$tmp/shift.s"
  cc -std=c11 -Wall -Wextra -Werror -O2 -DMODE="$mode" "$root/tests/dto_native_shift_driver.c" "$tmp/shift.s" -o "$tmp/shift"
  "$tmp/shift"
  mode=$((mode+1))
done
for body in '1 >> 2' '1 << 2' '1 > > > 2' 'true >>> 2' '1 >>> false' '1 >>> 1.0' '1 >>>> 2'; do
  printf 'pub fnc main(): int { return %s; }\n' "$body" > "$tmp/reject.atto"
  if "$compiler" emit-call-asm x86_64 "$tmp/reject.atto" > "$tmp/reject.s"; then echo "unexpected admission: $body"; exit 1; fi
  test ! -s "$tmp/reject.s"
done
git init -q "$tmp/db"
git -C "$tmp/db" fetch --no-tags --depth=1 https://github.com/atto-lang/atto-db.git e63185c9099bb4c80d7740079347305d17147956
git -C "$tmp/db" checkout --detach FETCH_HEAD
test "$(git -C "$tmp/db" rev-parse HEAD)" = e63185c9099bb4c80d7740079347305d17147956
python3 "$tmp/db/reference/dto_wire_byte_guests.py" "$tmp/db/fixtures/dto-wire-v1.tsv" "$tmp/guests"
cat > "$tmp/byte.c" <<'C'
#include <stdint.h>
#include <stdio.h>
struct outcome { int64_t value; uint64_t tag,effect; };
extern void oresforge_entry_effect(struct outcome *);
int main(void) { struct outcome o={-1,1,1}; oresforge_entry_effect(&o); if(o.tag||o.effect||o.value<0||o.value>255)return 1; printf("%d\n",(int)o.value); }
C
declare -A seen=()
count=0
while IFS=$'\t' read -r name expected; do
  [[ "$name" =~ ^[a-zA-Z0-9_-]+\.atto$ && "$expected" =~ ^[0-9]+$ && -z "${seen[$name]+present}" ]]
  seen[$name]=1
  "$compiler" emit-call-asm x86_64 "$tmp/guests/$name" > "$tmp/byte.s"
  cc -std=c11 -O2 "$tmp/byte.c" "$tmp/byte.s" -o "$tmp/byte"
  actual="$("$tmp/byte")"
  test "$actual" = "$expected"
  echo "DTO_BYTE $name $actual"
  count=$((count+1))
done < "$tmp/guests/manifest.tsv"
test "$count" -eq 84
