#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
for mode in strict sanitizer; do
  flags=(-O2)
  if [[ $mode == sanitizer ]]; then flags=(-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -fno-pie -no-pie); fi
  "${CXX:-g++}" -std=c++20 -Wall -Wextra -Wconversion -Wpedantic -Werror "${flags[@]}" -I. tests/declaration_identity_census.cpp -o "$work/census"
  "$work/census" > "$work/vectors"
  printf '%s  %s\n' '1ef719c495e56107c7d0179c7b9cb530d566a7feca1d4ac1850cb227addf19ff' "$work/vectors" | sha256sum -c -
done
