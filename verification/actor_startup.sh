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
cat >>"$out/worker.atto" <<'ATTO'
pub async routine main(): void {
  let int seed = 40;
  val a = spawn Worker() with { supervisor = workers; init { delta = 2; seed = seed + 2; } };
  await a.get_ready();
  set seed <- 99;
  val b = spawn Worker() with { supervisor = workers; init { seed = seed; delta = 3; } };
  await b.get_ready();
  a.send(4);
  a.send(9223372036854775807);
  a.send(2);
  a.send(3);
  a.send(1);
  b.send(1);
  return;
}
ATTO
"$out/emit" "$out/worker.atto" >"$out/caller.cpp"
clang++ -std=c++20 -I. -pthread -Wall -Wextra -Werror "$out/caller.cpp" "$out/heap.o" runtime/scalar_actor.cpp -o "$out/caller"
test "$("$out/caller")" = $'44\n46\n49\n50\n97'
reject 's/delta = 2;//' E_INIT_MISSING
reject 's/delta = 2;/seed = 2;/' E_SPAWN_OPTION_DUPLICATE
reject 's/delta = 2;/other = 2;/' E_INIT_UNKNOWN
echo 'Caller snapshots and native replacement passed'
