#!/usr/bin/env bash
set -euo pipefail
compiler=${1:?Forge compiler}
cxx=${2:-g++}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
printf '#include <cstdio>\nextern "C" long long oresforge_entry();\nint main(){return std::printf("%%lld\\n",oresforge_entry())<0;}\n' > "$tmp/driver.cpp"
pos=0; neg=0
run() {
  printf '%s\n' "$1" > "$tmp/guest.atto"
  test "$("$compiler" run "$tmp/guest.atto")" = 42
  "$compiler" emit-asm x86_64 "$tmp/guest.atto" > "$tmp/guest.s"
  test -s "$tmp/guest.s"
  "$cxx" -x assembler "$tmp/guest.s" -x c++ "$tmp/driver.cpp" -o "$tmp/guest"
  test "$("$tmp/guest")" = 42
  pos=$((pos+1))
}
reject() {
  printf '%s\n' "$1" > "$tmp/guest.atto"
  for mode in run ir emit-asm; do
    args=("$mode")
    if [ "$mode" = emit-asm ]; then args+=(x86_64); fi
    if "$compiler" "${args[@]}" "$tmp/guest.atto" > "$tmp/out" 2>"$tmp/err"; then
      echo "unexpected acceptance: $1" >&2; exit 1
    fi
    test ! -s "$tmp/out"
    neg=$((neg+1))
  done
}
for intro in '' 'fnc ' 'routine '; do
  for prefix in 'int <-' 'int•' '<int>' '<int> <-' '<int> •'; do
    run "${intro}${prefix} twice(int x) { return x * 2; } pub fnc main(): int { return twice(21); }"
  done
done
run 'pub <int> main() { return 42; }'
run 'pub fnc main(): int { return 43 - 1; }'
for prefix in 'int < -' '<int> <- •' '<int> • <-' '<int> <- <-' '<int> • •' '<int> < -' '<int> *' '<>' '<bool>'; do
  reject "fnc $prefix main() { return 42; }"
done
reject 'fnc <int> main(): int { return 42; }'
reject 'fnc <int> main() -> int { return 42; }'
reject 'define actor A as <int> receive() { return 42; } end'
printf 'FORGE_PREFIX_NATIVE_GUESTS=%s NEGATIVE_COMMANDS_NO_ARTIFACT=%s\n' "$pos" "$neg"
