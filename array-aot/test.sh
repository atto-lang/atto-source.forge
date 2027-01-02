#!/usr/bin/env bash
# Compile every generated source on both emitters. Never rewrite the guest.
# The existing suites first check actual Wasm against the independent oracles.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
frontend="$(cd "${1:?atto-source.rs}" && pwd)"
tensor="$(cd "${2:?atto-tensor}" && pwd)"
autograd="$(cd "${3:?atto-autograd}" && pwd)"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
export FORGE_BATCH="$work/batch" FORGE_EMITTER="$work/atto-forge-array" WASM_EMITTER="$work/attoc"
mkdir "$FORGE_BATCH"
bash "$here/build.sh" "$frontend" "$FORGE_EMITTER" "$WASM_EMITTER"
cp "$here/collect.mjs" "$work/collect.mjs"
chmod +x "$work/collect.mjs"
(cd "$tensor" && node tests/fp64-dense.mjs "$work/collect.mjs" wasm)
(cd "$autograd" && node test/fp64-tape.mjs "$work/collect.mjs" wasm "$tensor")
cd "$FORGE_BATCH"
node "$here/batch.mjs"
for cxx in g++ clang++; do
  echo "Assembling and executing with $cxx"
  "$cxx" -std=c++20 -fno-exceptions -fno-rtti -O2 -fno-fast-math -ffp-contract=off \
    -I"$here" "$here/frame.cpp" test.cpp Guest*.s -o "$work/test"
  "$work/test"
done
echo "Instrumenting the runtime and native caller"
clang++ -std=c++20 -fno-exceptions -fno-rtti -O1 -ffp-contract=off \
  -fsanitize=address,undefined -fno-sanitize-recover=all \
  -I"$here" "$here/frame.cpp" test.cpp Guest*.s -o "$work/test-sanitized"
"$work/test-sanitized"
