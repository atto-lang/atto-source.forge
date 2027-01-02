#!/usr/bin/env bash
set -euo pipefail
compiler="$1"
cxx="$2"
work="$(mktemp -d)"
trap 'rm -rf -- "$work"' EXIT
cat > "$work/driver.cpp" <<'CPP'
#include <cstdint>
#include <iostream>
extern "C" std::int64_t oresforge_entry();
int main() { std::cout << oresforge_entry() << '\n'; }
CPP
test "$(git hash-object fixtures/vrtl-scalars/compute.atto)" = "41d2d2996afd7da02b57ddccb6c80ab5baf4b462"
test "$(git hash-object fixtures/vrtl-scalars/dsp.atto)" = "37e9eee288527be38f750eae26ee46d1224131bd"
test "$(git hash-object fixtures/vrtl-scalars/dsp_const_set.atto)" = "3a4c34e49784e5105dc9f712a5fd7aa3d5153da1"
for name in compute dsp dsp_const_set; do
  cat "fixtures/vrtl-scalars/$name.atto" > "$work/$name.atto"
  entry="$name"
  if [[ "$name" = dsp_const_set ]]; then entry=dsp; fi
  printf '\npub fnc main(): int { return vrtl_%s_fixture(); }\n' "$entry" >> "$work/$name.atto"
done
test "$(git hash-object fixtures/vrtl-scalars/clock.atto)" = 283459214b3d0dfcf4ebfed7972693de96736bd5
test "$(git hash-object fixtures/vrtl-scalars/restart.atto)" = 78c5a8202cbd360bbd18959bf86bcc47a47097f3
cat fixtures/vrtl-scalars/clock.atto > "$work/clock.atto"
printf '\n%s\n' 'pub fnc main(): int { return virtual_clock_fixture(); }' >> "$work/clock.atto"
cat fixtures/vrtl-scalars/restart.atto > "$work/restart.atto"
printf '\n%s\n' 'pub fnc main(): int { return restart_budget_fixture(); }' >> "$work/restart.atto"
cat > "$work/guarded_update.atto" <<'ATTO'
fnc choose(bool enabled): int {
  let int value = 10;
  if enabled then set value <- value + 2; fi
  if value eq 12 then set value <- value + 30; fi
  return value;
}
fnc lazy(int x): int {
  let int value = 42;
  if x neq 0 then set value <- 9223372036854775807 + x; fi
  return value;
}
pub fnc main(): int {
  if choose(false) neq 10 then return 1; fi
  if choose(true) neq 42 then return 2; fi
  return lazy(0);
}
ATTO
# Execute all lanes independently; preserve failure rather than skip DSP
# after a compute admission error.
failures=0
for name in compute dsp dsp_const_set guarded_update clock restart; do
  # Explicit checks are essential because bash disables errexit in if tests.
  if (set -euo pipefail
      "$compiler" emit-call-asm x86_64 "$work/$name.atto" > "$work/$name.s" || exit 1
      test -s "$work/$name.s" || exit 1
      "$compiler" emit-call-asm x86_64 "$work/$name.atto" > "$work/$name.repeat.s" || exit 1
      cmp "$work/$name.s" "$work/$name.repeat.s" || exit 1
      "$cxx" -Wall -Wextra -Werror -x assembler "$work/$name.s" -x c++ "$work/driver.cpp" -o "$work/$name" || exit 1
      (ulimit -s 256; timeout 10 "$work/$name") > "$work/stdout" 2> "$work/stderr" || exit 1
      printf '42\n' > "$work/expected" || exit 1
      cmp "$work/stdout" "$work/expected" || exit 1
      test ! -s "$work/stderr" || exit 1
      readelf -h "$work/$name" | grep -E 'Class:[[:space:]]*ELF64' || exit 1
      sha256sum "$work/$name" || exit 1
  ); then
      echo "VRTL_FORGE_SCALAR name=$name result=42 stack_kib=256"
  else
      failures=$((failures+1))
      echo "VRTL_FORGE_SCALAR name=$name qualification=FAILED" >&2
  fi
done
test "$failures" = 0
for body in \
  'const value = 1; if true then set value <- 42; fi return value;' \
  'let int value = 1; if true then set value <- false; fi return value;' \
  'if true then set missing <- 42; fi return 42;' \
  'let int value = 1; value = 42; return value;'; do
  printf 'pub fnc main(): int { %s }\n' "$body" > "$work/reject.atto"
  status=0
  "$compiler" emit-call-asm x86_64 "$work/reject.atto" > "$work/reject.s" 2> "$work/reject.err" || status=$?
  test "$status" = 1
  test ! -s "$work/reject.s"
  test -s "$work/reject.err"
done
echo 'VRTL_FORGE_GUARDED_UPDATE rejections=4'
