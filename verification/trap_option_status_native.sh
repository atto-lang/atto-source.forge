#!/usr/bin/env bash
set -euo pipefail
compiler="$1"
cxx="$2"
work="$(mktemp -d)"
trap 'rm -rf -- "$work"' EXIT
cat > "$work/driver.cpp" <<'CPP'
#include <cstdint>
#include <charconv>
#include <iostream>
#include <string_view>
struct Outcome { std::int64_t value; std::uint64_t tag, effect; };
static_assert(sizeof(Outcome)==24);
extern "C" void oresforge_entry_effect(Outcome*,std::int64_t,std::int64_t,std::int64_t,std::int64_t);
int main(int argc,char** argv) {
  if(argc!=2)return 2;
  std::int64_t n=0;
  std::string_view s(argv[1]);
  auto r=std::from_chars(s.data(),s.data()+s.size(),n);
  if(r.ec!=std::errc{} || r.ptr!=s.data()+s.size())return 2;
  Outcome out{-99,99,99};
  oresforge_entry_effect(&out,n,0,0,0);
  std::cout<<out.value<<' '<<out.tag<<' '<<out.effect<<'\n';
}
CPP
build() {
  printf 'pub fnc main(int n): int { %s }\n' "$1" > "$work/guest.atto"
  "$compiler" emit-call-asm x86_64 "$work/guest.atto" > "$work/guest.s"
  test -s "$work/guest.s"
  # Closed scalar profile: no heap allocator calls or trap Err construction.
  ! grep -E 'call[[:space:]]+[^[:space:]]*(malloc|calloc|realloc|operator_new|_Znwm)' "$work/guest.s"
  "$cxx" -std=c++20 -x assembler "$work/guest.s" -x c++ "$work/driver.cpp" -o "$work/guest"
}
count=0
check() {
  local actual
  actual="$(timeout 10 "$work/guest" "$1")"
  test "$actual" = "$2"
  count=$((count+1))
}
for spelling in trap trap!; do
  for query in is_ok is_err; do
    for init in 'Some(n)' 'None'; do
      build "val Option<int> item = $init; return ($spelling item).$query() ? 42 : 7;"
      expected=7
      if [[ "$init" == 'Some(n)' && "$query" == is_ok ]] ||
         [[ "$init" == None && "$query" == is_err ]]; then expected=42; fi
      for n in -9223372036854775808 -1 0 1 9223372036854775807; do
        check "$n" "$expected 0 0"
      done
    done
  done
done
build 'val Option<int> item = Some(n + 1); return (trap! item).is_ok() ? 42 : 7;'
check 9223372036854775807 '0 0 65537'
check 1 '42 0 0'
build 'val Option<int> item = Some(Integer.div_trunc(42, n)); return (trap! item).is_err() ? 7 : 42;'
check 0 '0 0 65538'
check 1 '42 0 0'
build 'val Option<int> item = if n eq 0 then None else Some(Integer.div_trunc(42, n)) fi; return (trap! item).is_ok() ? 42 : 7;'
check 0 '7 0 0'
check 1 '42 0 0'
build 'val Option<int> item = None; return (trap! item).is_ok() ? Integer.div_trunc(1, n) : 42;'
check 0 '42 0 0'
build 'val Option<int> item = None; return (trap! item).is_err() ? Integer.div_trunc(1, n) : 42;'
check 0 '0 0 65538'
test "$count" = 48
negative=0
for body in   'val Option<int> item = Some(n); return (trap! other).is_ok() ? 42 : 7;'   'val Option<int> item = Some(n); return (trap! item).is_ok(1) ? 42 : 7;'   'val Option<int> item = Some(n); return (trap! item).unwrap() ? 42 : 7;'   'val Option<bool> item = None; return (trap! item).is_ok() ? 42 : 7;'   'val Option<int> n = Some(1); return (trap! n).is_ok() ? 42 : 7;'   'val Option<int> item = Some(n); return (trap! item).is_ok() ? item : 7;'   'val Option<int> item = Some(n); return (trap! item).is_ok() ? unknown() : 7;'   'val Option<int> item = Some(n); return (trap! item).is_ok() ? 42 : 7; return 1;'; do
  printf 'pub fnc main(int n): int { %s }\n' "$body" > "$work/bad.atto"
  status=0
  "$compiler" emit-call-asm x86_64 "$work/bad.atto" > "$work/bad.s" 2> "$work/bad.err" || status=$?
  test "$status" = 1
  test ! -s "$work/bad.s"
  test -s "$work/bad.err"
  negative=$((negative+1))
done
test "$negative" = 8
echo "FORGE_TRAP_OPTION_STATUS native=$count negative=$negative failures=0"
