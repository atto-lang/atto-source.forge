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
run_guest() {
  local name="$1"
  "$compiler" emit-call-asm x86_64 "$work/$name.atto" > "$work/$name.s"
  test -s "$work/$name.s"
  "$compiler" emit-call-asm x86_64 "$work/$name.atto" > "$work/$name.repeat.s"
  cmp "$work/$name.s" "$work/$name.repeat.s"
  "$cxx" -x assembler "$work/$name.s" -x c++ "$work/driver.cpp" -o "$work/$name"
  (ulimit -s 256; timeout 10 "$work/$name") > "$work/stdout" 2> "$work/stderr"
  printf '42\n' > "$work/expected"
  cmp "$work/expected" "$work/stdout"
  test ! -s "$work/stderr"
  echo "VRTL_NATIVE_GUEST name=$name result=42"
}

test "$(git hash-object fixtures/vrtl-scalars/compute.atto)" = "41d2d2996afd7da02b57ddccb6c80ab5baf4b462"
test "$(git hash-object fixtures/vrtl-scalars/dsp.atto)" = "db4f9b451b28dfe5bfb3383febd05d37999dc0db"
for name in compute dsp; do
  cat "fixtures/vrtl-scalars/$name.atto" > "$work/$name.atto"
  printf '\npub fnc main(): int { return vrtl_%s_fixture(); }\n' "$name" >> "$work/$name.atto"
done
# Execute both lanes independently; preserve failure rather than skip DSP
# after a compute admission error.
failures=0
for name in compute dsp; do
  # Explicit checks are essential because bash disables errexit in if tests.
  if (set -euo pipefail
      "$compiler" emit-call-asm x86_64 "$work/$name.atto" > "$work/$name.s" || exit 1
      test -s "$work/$name.s" || exit 1
      "$compiler" emit-call-asm x86_64 "$work/$name.atto" > "$work/$name.repeat.s" || exit 1
      cmp "$work/$name.s" "$work/$name.repeat.s" || exit 1
      "$cxx" -x assembler "$work/$name.s" -x c++ "$work/driver.cpp" -o "$work/$name" || exit 1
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
