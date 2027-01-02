#!/usr/bin/env bash
set -euo pipefail
forge=$1
cxx=$2
root=$(cd "$(dirname "$0")/.." && pwd -P)
work=$(mktemp -d)
work=$(cd "$work" && pwd -P)
trap 'rm -rf "$work"' EXIT
compile() {
  "$forge" --hosted-expression-stdio-v1 "$work/input.atto" -o "$work/guest.cpp"
}
link() {
  "$cxx" -std=c++20 -O2 -Wall -Wextra -Werror -pedantic -I"$root/include" \
    "$work/guest.cpp" "$@" -o "$work/guest"
}
run() {
  result=0
  "$work/guest" > "$work/out" || result=$?
  test "$result" = "$1"
  cmp "$work/out" "$work/expected"
}

cat > "$work/input.atto" <<'ATTO'
fnc trace(int n): int {
  stdio.println(n);
  return n;
}

fnc sum(int a, int b): int {
  return a + b;
}

fnc pairs(int remaining): int {
  let left = remaining;
  let int total = 0;
  while left >= 2 do
    set left <- left - 2;
    set total <- total + 1;
  done
  if total == 0 do
    return -1;
  fi
  return total;
}

pub fnc main(): int {
  val first = pairs(7);
  if first > 0 do
    stdio.println("pairs\u003a");
    stdio.println(first);
  else
    stdio.println(9223372036854775807 + 1);
  fi
  stdio.println(pairs(0));
  stdio.println(sum(trace(6), trace(4) * 2));
  stdio.println(-9223372036854775808);
  return (2 + 6) * 5;
}
ATTO
compile
"$forge" --hosted-expression-stdio-v1 "$work/input.atto" -o "$work/repeat.cpp"
cmp "$work/guest.cpp" "$work/repeat.cpp"
printf 'pairs:\n3\n-1\n6\n4\n14\n-9223372036854775808\n' > "$work/expected"
link "$root/runtime/HostedStdout.cpp"
run 40
if link 2>/dev/null; then echo "missing stdout provider accepted" >&2; exit 1; fi

# A provider failure aborts the running guest before the next statement.
cat > "$work/refuse.cpp" <<'CPP'
#include <cstddef>
#include <cstdlib>
extern "C" int atto_host_stdout_record(const unsigned char*, std::size_t) {
  static bool called=false;
  if(called) std::abort();
  called=true;
  return 1;
}
CPP
link "$work/refuse.cpp"
: > "$work/expected"
run 74

echo 'pub fnc main(): int { stdio.println(9223372036854775807 + 1); return 0; }' > "$work/input.atto"
compile
link "$root/runtime/HostedStdout.cpp"
run 70
echo 'pub fnc main(): int { return (2 + 5 * 6); }' > "$work/input.atto"
compile
link
run 32

# A rejected input must not publish a partial translation or replace prior output.
echo sentinel > "$work/guest.cpp"
for body in \
  'val x = 3; set x <- 5; return 0;' \
  'if 2 do return 0; fi return 0;' \
  'if 1 < 2 do val x = 1; fi return x;' \
  'if 1 < 2 do return 1; fi' \
  'let x = 0; while x > 0 do set x <- x - 1; return 0;' \
  'val x = 2; val x = 4; return 0;' \
  'stdio.println(9223372036854775808); return 0;' \
  'stdio.println("\q"); return 0;' \
  'stdio.println(unbound); return 0;' \
  'stdio.println(missing(3)); return 0;' \
  'stdio.println(twice(3, 4)); return 0;' \
  'stdio.println(3); return 0; stdio.println(5);'; do
  printf 'fnc twice(int x): int { return x * 2; }\npub fnc main(): int { %s }\n' "$body" > "$work/input.atto"
  if compile 2>"$work/diagnostic"; then echo "accepted $body" >&2; exit 1; fi
  grep -Eq '^E_[A-Z_]+ byte=[0-9]+$' "$work/diagnostic"
  test "$(cat "$work/guest.cpp")" = sentinel
done
echo 'PASS hosted expression stdio, control flow, ordering and failure paths'
