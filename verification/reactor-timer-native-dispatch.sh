#!/usr/bin/env bash
set -euo pipefail
compiler=${1:?Forge compiler}
cc=${2:?C compiler}
cxx=${3:?C++ compiler}
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd -P)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
case "$(uname -m)" in
  x86_64) arch=x86_64 ;;
  aarch64|arm64) arch=arm64 ;;
  *) exit 2 ;;
esac

# The host supplies the timer registration. Its continuation invokes
# this separately compiled Atto entry after the scheduler claims it.
cat > "$work/guest.atto" <<'ATTO'
fnc twice(int value): int { return value * 2; }
pub fnc main(): int { return twice(21); }
ATTO
"$compiler" emit-asm "$arch" "$work/guest.atto" > "$work/guest.s"
grep -Fxq 'oresforge_entry:' "$work/guest.s"
"$cc" -std=c11 -O2 -I"$root/shared" -c "$root/shared/oreslang/runtime/NativeTimerWheel.c" -o "$work/wheel.o"
"$cxx" -std=c++17 -O2 -pthread -Wall -Wextra -Wpedantic -Werror \
  -DFORGE_TIMER_NATIVE_DISPATCH -I"$root/runtime" -I"$root/shared" \
  "$root/verification/shared_reactor_pool_test.cpp" "$work/guest.s" "$work/wheel.o" -o "$work/guest"
"$work/guest"
