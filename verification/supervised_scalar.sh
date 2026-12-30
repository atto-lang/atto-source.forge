#!/bin/sh
# Adapter for the shared supervised lifecycle profile. FORGE_LIFECYCLE_BUILD
# points to a private directory prepared by supervised_scalar_test.sh.
set -eu
test "$#" -eq 1
build=${FORGE_LIFECYCLE_BUILD:?}
root=$(CDPATH='' cd "$(dirname "$0")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
"$build/compiler" "$1" > "$work/program.cpp"
"${CXX:-c++}" -std=c++20 -I"$root" -pthread -Wall -Wextra -Werror \
    "$work/program.cpp" "$build/heap.o" "$build/actor.o" "$build/host.o" -o "$work/program"
"$work/program"
