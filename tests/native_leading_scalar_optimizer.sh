#!/usr/bin/env bash
set -euo pipefail
compiler=$(realpath "$1")
root=$(cd "$(dirname "$0")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
comparisons=0; variants=0; controls=0
for style in angle bullet; do
  prefix='<int>'
  if [[ "$style" == bullet ]]; then prefix='int •'; fi
  for op in add sub mul; do
    case "$op" in
      add) operator='+'; expected=8888888;;
      sub) operator='-'; expected=-6419754;;
      mul) operator='*'; expected=9449772114007;;
    esac
    id="$style-$op"
    printf 'pub fnc main(): int { const f = %s |int x,int y| -> x %s y; return f(1234567,7654321); }\n' "$prefix" "$operator" > "$work/$id.atto"
    "$compiler" "$work/$id.atto" -o "$work/$id.cpp"
    # Only adapt exact unique emitted input nodes and the output boundary.
    # No replacement of checked operations, argument slots, or branches.
    node --input-type=module - "$work/$id.cpp" "$work/$id-probe.cpp" "$op" <<'JS'
    import assert from 'node:assert/strict';
    import {readFileSync,writeFileSync} from 'node:fs';
    const [input,output,op]=process.argv.slice(2);
    let text=readFileSync(input,'utf8');
    const once=(pattern,replacement)=>{
      assert.equal([...text.matchAll(new RegExp(pattern.source,'g'))].length,1,String(pattern));
      text=text.replace(pattern,replacement);
    };
    assert.equal([...text.matchAll(new RegExp('atto::forge::checked_'+op+'\\(','g'))].length,1);
    once(/int main\(\) \{/, 'extern "C" int atto_test_probe(atto::forge::i64 a, atto::forge::i64 b, atto::forge::i64* out) {');
    once(/(std::optional<atto::forge::i64> v\d+\{)1234567(\};)/,'$1a$2');
    once(/(std::optional<atto::forge::i64> v\d+\{)7654321(\};)/,'$1b$2');
    once(/std::printf\("%lld\\n", static_cast<long long>\(\*(v\d+)\)\);/,'*out = *$1;');
    writeFileSync(output,text);
    JS
    for cxx in g++ clang++; do
      for opt in 0 2 3; do
        "$cxx" -std=c++20 "-O$opt" -I "$root/include" "$work/$id-probe.cpp" "$root/tests/native_leading_scalar_optimizer_driver.cpp" -o "$work/probe"
        result=$("$work/probe" "$op")
        [[ "$result" =~ ^FORGE_NATIVE_OPT_PASS\ op=$op\ comparisons=69753\ traps=[1-9][0-9]*$ ]]
        echo "$style $cxx O$opt $result"
        sha256sum "$work/$id.cpp" "$work/$id-probe.cpp" "$work/probe"
        comparisons=$((comparisons+69753)); variants=$((variants+1))
      done
      "$cxx" -std=c++20 -O2 -I "$root/include" "$work/$id.cpp" -o "$work/control"
      test "$("$work/control")" = "$expected"
      controls=$((controls+1))
    done
  done
  # Unmodified emitted program controls: intermediate overflow and unused
  # actual arguments cannot be optimized away; shadowing uses the formal.
  for kind in intermediate unused shadow; do
    case "$kind" in
      intermediate) body="const f = $prefix |int x| -> x; return f(9223372036854775807)+f(1)-f(1);";;
      unused) body="const f = $prefix |int x,int y| -> x; return f(42,9223372036854775807+1);";;
      shadow) body="const x = 99; const f = $prefix |int x| -> x+2; return f(40);";;
    esac
    printf 'pub fnc main(): int { %s }\n' "$body" > "$work/control.atto"
    "$compiler" "$work/control.atto" -o "$work/control-$style-$kind.cpp"
    for cxx in g++ clang++; do
      for opt in 0 2 3; do
        "$cxx" -std=c++20 "-O$opt" -I "$root/include" "$work/control-$style-$kind.cpp" -o "$work/control"
        status=0; "$work/control" > "$work/stdout" 2> "$work/stderr" || status=$?
        if [[ "$kind" == shadow ]]; then
          test "$status" = 0; test "$(cat "$work/stdout")" = 42; test ! -s "$work/stderr"
        else
          test "$status" = 70; test ! -s "$work/stdout"; grep -Fxq E_OVERFLOW "$work/stderr"
        fi
        controls=$((controls+1))
      done
    done
  done
done
test "$variants" = 36; test "$comparisons" = 2511108; test "$controls" = 48
echo "FORGE_NATIVE_OPTIMIZER_PASS variants=$variants comparisons=$comparisons controls=$controls"
