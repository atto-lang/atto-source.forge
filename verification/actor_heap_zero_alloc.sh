#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
for cc in gcc clang; do
 for opt in 1 2; do
  "$cc" -std=c11 -O"$opt" -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -I. verification/actor_i64_heap_zero_alloc.c runtime/arena/ActorOwnedI64Heap.c -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free -o "$tmp/heap"
  "$tmp/heap"
 done
done
z3 -smt2 verification/formal/actor-heap-capacity-v1.smt2 > "$tmp/actual"
cat "$tmp/actual"
{ for i in $(seq 1 8); do echo unsat; done; for i in $(seq 1 3); do echo sat; done; } > "$tmp/expected"
diff -u "$tmp/expected" "$tmp/actual"
