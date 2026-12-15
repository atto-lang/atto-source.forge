#!/usr/bin/env python3
"""Actual x86-64 compiler-generated guests, not a host match evaluator."""
import pathlib
import subprocess
import sys
import tempfile

compiler = str(pathlib.Path(sys.argv[1]).resolve())
def invoke(args):
    return subprocess.run(args, capture_output=True, timeout=30)
def run(args):
    p = invoke(args)
    if p.returncode:
        raise RuntimeError((args, p.returncode, p.stderr.decode(errors="replace")))
    return p.stdout

choose = """fnc choose(bool outer, bool inner): int {
 val int result = match outer over
 on true -> {
   val int nested = match inner over
     on true -> { val int local = 4; return local; }
     on false -> { return 7; }
   end;
   val int after = nested * 10;
   return after + 2;
 }
 on false -> { return 3; }
 end;
 return result + 100;
}
"""
cases = [(choose + f"pub fnc main(): int {{ return choose({a}, {b}); }}", n, 0)
         for a,b,n in [("true","true",142),("true","false",172),("false","true",103),("false","false",103)]]
cases += [
 ("pub fnc main(): int { return match false over on false -> 42, on true -> 7 end; }",42,0),
 ("fnc fail(int x): int { return x+1; } pub fnc main(): int { return match false over on true -> { val int local = fail(9223372036854775807); return local; } on false -> { return 42; } end; }",42,0),
 ("fnc fail(int x): int { return x+1; } pub fnc main(): int { return match true over on true -> { val int local = fail(9223372036854775807); return local; } on false -> { return 42; } end; }",0,65537),
 ("pub fnc main(): int { val int a = match true over on true -> { val int local=40; return local; } on false -> { return 0; } end; val int b=match false over on true -> { return 0; } on false -> { val int local=2; return local; } end; return a+b; }",42,0),
]
negatives = [
 "pub fnc main(): int { return match true over on true -> { return 42; } end; }",
 "pub fnc main(): int { return match true over on true -> 42, on true -> 7 end; }",
 "pub fnc main(): int { return match 1 over on true -> 42, on false -> 7 end; }",
 "pub fnc main(): int { return match true over on true -> { return false; } on false -> { return 7; } end; }",
 "pub fnc main(): int { return match true over on true -> { val int x = false; return x; } on false -> { return 7; } end; }",
 "pub fnc main(): int { val int a=match true over on true -> { val int local=42; return local; } on false -> { return 7; } end; return local; }",
 "pub fnc main(): int { return match true over on true -> { return 1; return 2; } on false -> { return 7; } end; }",
 "pub fnc main(): int { return match true over on true -> { val int x=1; val int x=2; return x; } on false -> { return 7; } end; }",
]
with tempfile.TemporaryDirectory() as tmp:
    root=pathlib.Path(tmp)
    source=root/"main.atto"; assembly=root/"guest.s"; driver=root/"driver.c"; exe=root/"guest"
    driver.write_text('#include <stdint.h>\n#include <inttypes.h>\n#include <stdio.h>\nstruct outcome { int64_t value; uint64_t tag,effect; };\nextern void oresforge_entry_effect(struct outcome*);\nint main(void){struct outcome o={-1,UINT64_MAX,UINT64_MAX};oresforge_entry_effect(&o);return printf("%" PRId64 " %" PRIu64 " %" PRIu64 "\\n",o.value,o.tag,o.effect)<0;}\n')
    for text,expected,effect in cases:
        source.write_text(text)
        cmd=[compiler,"emit-call-asm","x86_64",str(source)]
        code=run(cmd)
        assert code and run(cmd)==code, "nondeterministic assembly"
        assembly.write_bytes(code)
        run(["cc","-std=c11","-Wall","-Wextra","-Werror",str(driver),str(assembly),"-o",str(exe)])
        actual=run([str(exe)])
        assert actual==f"{expected} 0 {effect}\n".encode(),(text,actual)
    for text in negatives:
        source.write_text(text)
        p=invoke([compiler,"emit-call-asm","x86_64",str(source)])
        assert p.returncode!=0 and not p.stdout,(text,p.stdout,p.stderr)
    print(f"FORGE_CLOSED_BOOL_MATCH_NATIVE_PASS cases={len(cases)} negatives={len(negatives)}")
