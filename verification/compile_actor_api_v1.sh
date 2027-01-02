#!/bin/sh
# Compile INPUT.atto to a native executable with the runtime beside COMPILER.
set -eu
[ "$#" = 3 ] || exit 2
root=$(CDPATH='' cd "$(dirname "$0")/.." && pwd)
out=$(dirname "$1")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
"$1" "$2" > "$work/guest.cpp"
"${CXX:-c++}" -std=c++20 -pthread -Wall -Wextra -Werror -I"$root" "$work/guest.cpp" \
    "$out/heap.o" "$out/actor.o" "$out/api.o" -o "$3"
