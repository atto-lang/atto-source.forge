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
  echo "VRTL_FORGE_POLICY name=$name result=42"
}
cat fixtures/vrtl-scalar/restart.atto > "$work/restart.atto"
printf '\npub fnc main(): int { return restart_budget_fixture(); }\n' >> "$work/restart.atto"
run_guest restart
cat fixtures/vrtl-scalar/clock.atto > "$work/clock.atto"
printf '\npub fnc main(): int { return virtual_clock_fixture(); }\n' >> "$work/clock.atto"
run_guest clock
cat fixtures/vrtl-scalar/dsp-canonical.atto > "$work/dsp-canonical.atto"
printf '\npub fnc main(): int { return vrtl_dsp_fixture(); }\n' >> "$work/dsp-canonical.atto"
run_guest dsp-canonical
cat fixtures/vrtl-scalar/dsp.atto > "$work/dsp.atto"
printf '\npub fnc main(): int { return vrtl_dsp_fixture(); }\n' >> "$work/dsp.atto"
run_guest dsp
cat fixtures/vrtl-scalar/compute.atto > "$work/compute.atto"
printf '\npub fnc main(): int { return vrtl_compute_fixture(); }\n' >> "$work/compute.atto"
run_guest compute
