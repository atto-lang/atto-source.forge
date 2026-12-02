#!/usr/bin/env bash
set -euo pipefail
compiler="$1"
cxx="$2"
fixture="$3"
work="$(mktemp -d)"
trap 'rm -rf -- "$work"' EXIT
test "$(git hash-object "$fixture")" = "b2e900250142f1d2b0a05d503427c1da5e1d5aec"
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
cat "$fixture" > "$work/fixture.atto"
printf '\npub fnc main(): int { return lifecycle_fixture(); }\n' >> "$work/fixture.atto"
run_guest fixture
count=0
for state in -1 0 1 2 3 4; do
  name="matrix-state-$state"
  cat "$fixture" > "$work/$name.atto"
  printf '\npub fnc main(): int {\n' >> "$work/$name.atto"
  for event in -1 0 1 2 3 4; do
    expected=0
    case "$state:$event" in
      1:1) expected=2;;
      1:3|2:2|2:3) expected=3;;
    esac
    count=$((count+1))
    printf '  if lifecycle_transition(%s, %s) neq %s then return %s; fi\n' "$state" "$event" "$expected" "$count" >> "$work/$name.atto"
  done
  printf 'return 42; }\n' >> "$work/$name.atto"
  run_guest "$name"
done
test "$count" = 36
# Continuations on both sides must reach the same suffix, without re-running
# the outer predicate or evaluating an untaken overflowing return.
cat > "$work/nested.atto" <<'ATTO'
fnc choose(int a,int b): int {
  if a eq 1 then
    if b eq 2 then return 11; fi
  else
    if b eq 3 then return 13; fi
  fi
  if b eq 4 then return 9223372036854775807 + b; fi
  return 9;
}
pub fnc main(): int {
  if !(choose(1,2) eq 11) then return 1; fi
  if !(choose(0,3) eq 13) then return 2; fi
  if !(choose(1,3) eq 9) then return 3; fi
  if !(choose(0,2) eq 9) then return 4; fi
  return 42;
}
ATTO
run_guest nested
negative=0
for body in 'if true then if false then return 1; fi fi' 'if !1 then return 1; fi return 42;' 'if true then return 1; else return 2; fi return 42;'; do
  printf 'pub fnc main(): int { %s }\n' "$body" > "$work/reject.atto"
  status=0
  "$compiler" emit-call-asm x86_64 "$work/reject.atto" > "$work/reject.s" 2> "$work/reject.err" || status=$?
  test "$status" = 1
  test ! -s "$work/reject.s"
  test -s "$work/reject.err"
  negative=$((negative+1))
done
# Check the existing malformed !eq boundary diagnostic and empty artifact,
# while retaining the newly supported prefix Boolean operator.
printf '%s\n' 'pub fnc main(): int { return 1 !equation 2 ? 3 : 4; }' > "$work/reject.atto"
status=0
"$compiler" emit-call-asm x86_64 "$work/reject.atto" > "$work/reject.s" 2> "$work/reject.err" || status=$?
test "$status" = 1
test ! -s "$work/reject.s"
grep -Fq 'invalid character' "$work/reject.err"
negative=$((negative+1))
cat > "$work/bang-boundary.atto" <<'ATTO'
fnc negate(bool equation): bool { return !equation; }
pub fnc main(): int {
  if !negate(false) then return 1; fi
  if negate(true) then return 2; fi
  if 1 !eq 2 then return 42; fi
  return 3;
}
ATTO
run_guest bang-boundary
cat > "$work/bool-named.atto" <<'ATTO'
fnc choose(b:bool, x:int):int { return b ? x : 7; }
fnc both(bool a,bool b):bool { return a && b; }
pub fnc main():int {
  if choose(x:42,b:true) neq 42 then return 1; fi
  if choose(x:42,b:false) neq 7 then return 2; fi
  if !both(true,true) then return 3; fi
  if both(true,false) then return 4; fi
  return 42;
}
ATTO
run_guest bool-named
reject_typed() {
  local src="$1" diagnostic="$2" status=0
  printf '%s\n' "$src" > "$work/reject.atto"
  "$compiler" emit-call-asm x86_64 "$work/reject.atto" > "$work/reject.s" 2> "$work/reject.err" || status=$?
  test "$status" = 1
  test ! -s "$work/reject.s"
  grep -Fq "$diagnostic" "$work/reject.err"
  negative=$((negative+1))
}
reject_typed 'fnc f(bool b):bool{return b;} fnc main():int{return f(1) ? 42 : 7;}' 'int is not a Boolean argument'
reject_typed 'fnc f(int x):int{return x;} fnc main():int{return f(true);}' 'Boolean is not an int argument'
reject_typed 'fnc f(bool b,int x):int{return b ? x : 7;} fnc main():int{return f(x:true,b:42);}' 'int is not a Boolean argument'
reject_typed 'fnc main(bool b):int{return b ? 42 : 7;}' 'Boolean entry parameter requires explicit int adapter'
reject_typed 'fnc f(bool b):int{return b+1;} fnc main():int{return 42;}' 'Boolean is not an int'
echo "VRTL_NATIVE_LIFECYCLE fixture_checks=13 matrix_cases=$count nested_checks=4 negative=$negative failures=0"

# Execute the exact same scalar fixture used by Rust, LLVM and JS.
admission="$4"
test "$(git hash-object "$admission")" = "87cbbdcabc55fb25ffda29c54519769fd7f0a339"
cat "$admission" > "$work/admission.atto"
printf '\n%s\n' 'pub fnc main(): int { return vrtl_fixture(); }' >> "$work/admission.atto"
run_guest admission
echo "VRTL_SHARED_ADMISSION fixture_checks=8 failures=0"
