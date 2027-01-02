#!/bin/sh
# Build the opt-in actor compiler and its matching native runtime in OUT.
set -eu
[ "$#" = 1 ] || exit 2
root=$(CDPATH='' cd "$(dirname "$0")/.." && pwd)
out=$1
mkdir -p "$out"
: "${CC:=cc}" "${CXX:=c++}"
compile() {
    "$CXX" -std=c++20 -pthread -Wall -Wextra -Werror -I"$root" "$@"
}
compile "$root/compiler/actor_api_v1.cpp" -o "$out/forge-actor-api"
"$CC" -std=c11 -Wall -Wextra -Werror -c "$root/runtime/arena/ActorOwnedI64Heap.c" -o "$out/heap.o"
compile -c "$root/runtime/scalar_actor.cpp" -o "$out/actor.o"
compile -c "$root/runtime/actor_api_v1.cpp" -o "$out/api.o"
