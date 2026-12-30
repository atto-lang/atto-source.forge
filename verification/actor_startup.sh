#!/usr/bin/env bash
set -eu
cd "$(dirname "$0")/.."
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
clang++ -std=c++20 -Wall -Wextra -Werror -I. compiler/actor_source.cpp verification/scalar_actor_stage0_emit.cpp -o "$out/emit"
cat >"$out/worker.atto" <<'ATTO'
define actor Worker as
  init { int seed; int delta; }
  let int count;
  on_start(): void {
    const data = self.take_init();
    self.count = data.seed - data.delta;
    return;
  }
  receive(int msg) -> int ::
    count = count + msg;
    return count;
  end
end
ATTO
"$out/emit" "$out/worker.atto" >"$out/worker.cpp"
clang -std=c11 -c runtime/arena/ActorOwnedI64Heap.c -o "$out/heap.o"
clang++ -std=c++20 -I. -pthread -Wall -Wextra -Werror "$out/worker.cpp" "$out/heap.o" runtime/scalar_actor.cpp verification/actor_startup.cpp -o "$out/test"
"$out/test"
for mutation in 's/int delta/int seed/' 's/data.delta/data.other/' 's/const data/let data/'; do
  sed "$mutation" "$out/worker.atto" >"$out/bad.atto"
  if "$out/emit" "$out/bad.atto" >"$out/bad.cpp"; then exit 1; fi
  test ! -s "$out/bad.cpp"
done
