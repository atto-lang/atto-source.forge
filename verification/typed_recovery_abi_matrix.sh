#!/usr/bin/env bash
set -euo pipefail
compiler=$(realpath "$1")
fixture=$(realpath "$2")
here=$(realpath "$(dirname "$0")")
test "$(git -C "$fixture" rev-parse HEAD)" = 9b092f4281961405e9e1a872f73b35101ca471c8
test "$(git -C "$fixture" rev-parse HEAD^{tree})" = 8aa11452d3605f98fa9153cb20237f71034b8357
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
# The pinned corpus predates the int-division decision (2026-12-31) and spells
# its one whole-number division `(inner(a,b)+c)/d`. Keep the corpus exact and
# translate that single line into a private copy; any other shape fails here.
adapt() {
    test "$(grep -Fc 'return (inner(a,b)+c)/d;' "$1")" -eq 1
    sed 's|return (inner(a,b)+c)/d;|return Integer.div_trunc(inner(a,b)+c,d);|' "$1" > "$2"
    test "$(diff "$1" "$2" | grep -c '^>')" -eq 1
}
adapt "$fixture/nested.atto" nested.atto
"$compiler" --typed-overflow-recovery-v1 nested.atto > guest.s
# A test-only variant asserts the SysV entry alignment at every helper.
# The unmodified assembly is also executed independently.
python3 - <<'PY'
from pathlib import Path
import re
source = Path("guest.s").read_text()
instrumented, n = re.subn(r'(?m)^(\.Lrecover_fn_[0-9]+:)$',
    r'\1\n  movq %rsp,%r11\n  andq $15,%r11\n  cmpq $8,%r11\n  jne .Lbad_alignment', source)
assert n == 2, n
Path("aligned.s").write_text(instrumented + '\n.text\n.Lbad_alignment:\n  ud2\n')
PY
for cc in gcc clang; do
  for variant in guest aligned; do
    "$cc" -c "$variant.s" -o guest.o
    test -z "$(nm -u guest.o)"
    "$cc" -shared -fPIC guest.o "$here/typed_recovery_abi_probe.S" -o guest.so
    python3 "$here/check_typed_recovery_abi.py" "$PWD/guest.so" | tee abi.log
    grep -Fx 'FORGE_ABI_RECOVERY_PASS calls=85683 inner_ok=38811,8034,3243,105 inner_caught=27720,5460,2310,0' abi.log
    echo "FORGE_ABI_MATRIX_PASS compiler=$cc variant=$variant"
  done
done
