#!/usr/bin/env bash
set -euo pipefail
work="$(mktemp -d)"
trap 'rm -rf -- "$work"' EXIT
cmake -S . -B "$work/build" -DBUILD_TESTING=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build "$work/build" --target oresforge --parallel 2
compiler="$work/build/oresforge"
cat > "$work/driver.cpp" <<'CPP'
#include <cstdint>
#include <cstdlib>
#include <iostream>
struct Outcome { std::int64_t value; std::uint64_t tag,effect; };
extern "C" void oresforge_entry_effect(Outcome*,std::int64_t,std::int64_t,std::int64_t,std::int64_t);
int main(int argc,char**argv){
  if(argc!=2)return 2;
  Outcome out{-99,99,99};
  oresforge_entry_effect(&out,std::strtoll(argv[1],nullptr,10),0,0,0);
  std::cout<<out.value<<' '<<out.tag<<' '<<out.effect<<'\n';
}
CPP
build(){
  printf 'pub fnc main(int n) -> Option<int> { %s }\n' "$1" > "$work/guest.atto"
  "$compiler" emit-call-asm x86_64 "$work/guest.atto" > "$work/guest.s"
  test -s "$work/guest.s"
  c++ -std=c++20 -O2 -x assembler "$work/guest.s" -x c++ "$work/driver.cpp" -o "$work/guest"
}
check(){ test "$(timeout 10 "$work/guest" "$1")" = "$2"; }
build 'if n eq 0 then return None; fi if n < 0 then return Some(42); fi return Some(Integer.div_trunc(42, n));'
check 0 '0 0 0'
check -1 '42 1 0'
check 1 '42 1 0'
check 2 '21 1 0'
build 'if n eq 0 then return Some(42); fi return Some(Integer.div_trunc(1, n - 1));'
check 0 '42 1 0'
check 2 '1 1 0'
build 'return if n eq 0 then None else Some(Integer.div_trunc(42, n)) fi;'
check 0 '0 0 0'
check 1 '42 1 0'
build 'if n eq 0 then return None; fi let int x = Integer.div_trunc(42, n); const int y = x + x; if y < 0 then return None; fi return Some(y);'
check 0 '0 0 0'
check -1 '0 0 0'
check 1 '84 1 0'
check 2 '42 1 0'
build 'let int x = Integer.div_trunc(42, n); return None;'
check 0 '0 0 65538'
check 1 '0 0 0'
build 'let int x = n + 1; return Some(x + x);'
check 2 '6 1 0'
check 9223372036854775807 '0 0 65537'
build 'if n >= 0 then if n eq 0 then return None; fi let int x = Integer.div_trunc(42, n); return Some(x); fi return Some(-1);'
check 0 '0 0 0'
check 1 '42 1 0'
check 2 '21 1 0'
check -1 '-1 1 0'
build 'if n eq 0 then if n eq 1 then return Some(Integer.div_trunc(1, n)); fi return Some(42); fi return None;'
check 0 '42 1 0'
check 1 '0 0 0'
negative=0
for body in 'if n then return None; fi return Some(1);' 'if n eq 0 then return Some(true); fi return Some(1);' 'if n eq 0 then return None; fi' 'if n eq 0 then return None; fi return Some(1); return None;' 'if n eq 0 then return None; else return Some(1); fi' 'let int n = 1; return Some(n);' 'let int x = true; return Some(x);' 'let int x = x; return Some(x);' 'let int x = 1; const int x = 2; return Some(x);' 'let mut int x = 1; return Some(x);' 'let int x = 1; set x <- 2; return Some(x);' 'if n eq 0 then if n eq 1 then return None; fi fi return Some(1);' 'if n eq 0 then let int x = 1; return Some(x); fi return Some(x);' 'if n eq 0 then if n then return None; fi return Some(1); fi return None;' ; do
  printf 'pub fnc main(int n) -> Option<int> { %s }\n' "$body" > "$work/bad.atto"
  if "$compiler" emit-call-asm x86_64 "$work/bad.atto" > "$work/bad.s" 2> "$work/bad.err"; then exit 1; fi
  test ! -s "$work/bad.s"
  test -s "$work/bad.err"
  negative=$((negative+1))
done
test "$negative" = 14
echo 'FORGE_OPTION_NESTED_NATIVE_PASS positive=22 negative=14'
