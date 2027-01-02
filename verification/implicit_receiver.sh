#!/usr/bin/env bash
set -euo pipefail
verifier=$(realpath "$1")
corpus=$(realpath "$2")
temp=$(mktemp -d)
trap 'rm -rf "$temp"' EXIT
cd "$temp"
echo 'extern long oresforge_entry(void); int main(void){return oresforge_entry()==42?0:1;}' > host.c
for name in private-helper arity family-over-free index-binder-does-not-leak scoped-shadow-does-not-leak sibling-branch-shadow; do
  "$verifier" "$corpus/$name.atto" >guest.s
  cc host.c guest.s -o guest
  ./guest
  echo "PASS $name"
done
reject() {
  local rc=0
  "$verifier" "$1" >out 2>err || rc=$?
  cat err
  test "$rc" = 1
  test ! -s out
  grep -Fq "$2" err
}
reject "$corpus/wrong-arity-no-free-fallback.atto" 'wrong implicit call arity'
for name in shadowed-parameter scoped-shadow-in-branch nested-branch-shadow index-binder-shadows-in-loop; do
  reject "$corpus/$name.atto" 'unqualified method call is shadowed'
done
sed 's/read() + 2/read() + 3/' "$corpus/family-over-free.atto" > varied.atto
"$verifier" varied.atto >guest.s
sed 's/==42/==43/' host.c > varied.c
cc varied.c guest.s -o varied
./varied
