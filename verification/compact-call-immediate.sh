#!/usr/bin/env bash
set -euo pipefail
cxx="${CXX:-c++}"
"$cxx" --version
build="$1"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
"$build/compact_call_immediate_test" "$work"
cat >"$work/driver.cpp" <<'CPP'
#include <cstdint>
#include <cstdlib>
struct Outcome {std::int64_t value;std::uint64_t tag;std::uint64_t effect;};
extern "C" void oresforge_entry_effect(Outcome*);
int main(int argc,char** argv){
 if(argc!=4)return 1;
 Outcome o{};
 oresforge_entry_effect(&o);
 return o.value==std::strtoll(argv[1],nullptr,10)&&o.tag==std::strtoull(argv[2],nullptr,10)&&o.effect==std::strtoull(argv[3],nullptr,10)?0:1;
}
CPP
passed=0
while read -r id value tag effect; do
 "$cxx" -std=c++20 -O2 -Wall -Wextra -Werror "$work/driver.cpp" "$work/case-$id.s" -o "$work/case-$id"
 "$work/case-$id" "$value" "$tag" "$effect"
 passed=$((passed+1))
done < "$work/expected.txt"
test "$passed" = 8
echo COMPACT_CALL_NATIVE_PASS cases="$passed"
