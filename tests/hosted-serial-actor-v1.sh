#!/usr/bin/env bash
set -euo pipefail
forge=$1 cxx=$2 actor_lib=$3
root=$(cd "$(dirname "$0")/.." && pwd -P)
work=$(mktemp -d)
work=$(cd "$work" && pwd -P)
trap 'rm -rf "$work"' EXIT
source_file=$work/guest.atto
output=$work/guest.cpp
compile() {
  "$forge" --hosted-serial-actor-v1 "$source_file" -o "$output"
}
guest() {
  cat > "$source_file" <<ATTO
define serial actor Ledger as
  state { let int balance = $1; }
  receive(ActorMail<int> item): void using $2 {
    val int delta = item.value;
    $3
    return;
  }
end
pub fnc main(): int {
  val first = spawn Ledger();
  $4
  return 0;
}
ATTO
}
write='self.handle_state(critical-write |cell| -> {
  cell.balance = cell.balance + delta;
});'
read='stdio.println(self.handle_state(critical-read |cell| -> cell.balance));'
effects='state.read, state.write'

# Inject a host that can reject the second record. It must not be retried.
cat > "$work/sink.cpp" <<'CPP'
#include <cstdio>
#include <cstdlib>
#include <cstddef>
extern "C" int atto_host_stdout_record(const unsigned char *p, std::size_t n) {
  static unsigned calls = 0;
  if (++calls == 2 && std::getenv("FAIL_SECOND")) return 1;
  return std::fwrite(p, 1, n, stdout) == n ? 0 : 1;
}
CPP
link_guest() {
  "$cxx" -std=c++20 -Wall -Wextra -Werror -pedantic -O2 -pthread \
      -I"$root" -I"$root/include" "$output" "$work/sink.cpp" "$actor_lib" -o "$work/native"
}

guest 10 'state.write, state.read' "$write $read" '
  val second = spawn Ledger();
  first.send(-2);
  second.send(13);
  first.send(5);
  second.send(-9);'
compile
cp "$output" "$work/reference.cpp"
compile
cmp "$work/reference.cpp" "$output"
link_guest
"$work/native" > "$work/out"
printf '8\n23\n13\n14\n' > "$work/expected"
cmp "$work/expected" "$work/out"
status=0
FAIL_SECOND=1 "$work/native" > "$work/out" || status=$?
test "$status" -eq 74
printf '8\n' > "$work/expected"
cmp "$work/expected" "$work/out"

# Last write overflows. The first turn's record survives and the loan on
# the second turn must be released before the actor heap is retired.
guest 0 "$effects" "$write $read" 'first.send(9_223_372_036_854_775_807); first.send(1);'
compile
link_guest
status=0
"$work/native" > "$work/out" 2> "$work/err" || status=$?
test "$status" -eq 70
grep -Fxq E_OVERFLOW "$work/err"
printf '9223372036854775807\n' > "$work/expected"
cmp "$work/expected" "$work/out"

# Disallow an incorrect declaration, loan use, or destination without
# overwriting a previously published artifact.
printf 'preserve' > "$output"
reject() {
  guest 0 "$1" "$2" "$3"
  status=0
  compile 2> "$work/err" || status=$?
  test "$status" -eq 2
  grep -q "^E_SERIAL_ACTOR_$4 " "$work/err"
  test "$(cat "$output")" = preserve
}
reject state.read "$write" '' EFFECT
reject state.write "$read" '' EFFECT
reject 'state.read, state.read' "$read" '' EFFECT
reject "$effects" 'self.balance = delta;' '' PROFILE
reject "$effects" 'self.handle_state(critical-read |s| -> { s.balance = delta; });' '' PROFILE
reject "$effects" 'self.handle_state(critical-write |s| -> { s.balance = item.value; });' '' INT
reject "$effects" "$write $read" 'unbound.send(1);' DESTINATION
reject "$effects" "$write $read" 'first.send("1");' INT
reject "$effects" "$write $read" 'first.send(9223372036854775808);' INT
reject "$effects" "$write $read" 'val first = spawn Ledger();' NAME
reject "$effects" "$write $read" 'val second = spawn Unknown();' PROFILE
