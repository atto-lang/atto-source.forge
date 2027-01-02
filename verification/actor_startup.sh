#!/usr/bin/env bash
set -eu
cd "$(dirname "$0")/.."
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
clang++ -std=c++20 -Wall -Wextra -Werror -I. compiler/actor_source.cpp verification/scalar_actor_stage0_emit.cpp -o "$out/emit"
cat >"$out/worker.atto" <<'ATTO'
define actor Worker as
  init { int seed; int delta; }
  state { let int count; }
  on_start(): void {
    const data = self.take_init();
    self.handle_state(critical-write |s| -> { s.count = data.seed - data.delta; });
    return;
  }
  receive(ActorMail<int> msg) -> int ::
    return self.handle_state(critical-write |s| -> {
      s.count = s.count + msg.value;
      return s.count;
    });
  end
end
ATTO
"$out/emit" "$out/worker.atto" >"$out/worker.cpp"
clang -std=c11 -c runtime/arena/ActorOwnedI64Heap.c -o "$out/heap.o"
clang++ -std=c++20 -I. -pthread -Wall -Wextra -Werror "$out/worker.cpp" "$out/heap.o" runtime/scalar_actor.cpp verification/actor_startup.cpp -o "$out/test"
"$out/test"
reject() {
  sed "$1" "$out/worker.atto" >"$out/bad.atto"
  if "$out/emit" "$out/bad.atto" >"$out/bad.cpp" 2>"$out/diagnostic"; then exit 1; fi
  test ! -s "$out/bad.cpp"
  grep -Fq "$2" "$out/diagnostic"
}
reject 's/int delta/int seed/' E_INIT_DUPLICATE
reject 's/data.delta/data.other/' E_INIT_UNKNOWN
reject 's/const data/let data/' E_INIT_TAKE
reject 's/state { let int count; }/let int count;/' E_ACTOR_FIELD
reject 's/critical-write/critical-read/' E_INIT_STATE
reject 's/|s|/|data|/' 'state binder collides'
reject 's/s.count = data/self.count = data/' 'unexpected token'
reject 's/ActorMail<int> msg/int msg/' 'receive parameter must be ActorMail'
