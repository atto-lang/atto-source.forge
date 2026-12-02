#!/usr/bin/env python3
"""Canonical remainder native-call regression; no replacement guest arithmetic."""
import pathlib
import subprocess
import sys
import tempfile

compiler = str(pathlib.Path(sys.argv[1]).resolve())
points = [-(1 << 63), -(1 << 63)+1, -2, -1, 0, 1, 2, (1 << 63)-2, (1 << 63)-1]
def invoke(args):
    return subprocess.run(args, capture_output=True, timeout=30)
def run(args):
    p = invoke(args)
    if p.returncode != 0:
        raise RuntimeError((args, p.returncode, p.stderr.decode(errors="replace")))
    return p.stdout

with tempfile.TemporaryDirectory() as tmp:
    root = pathlib.Path(tmp)
    source = root / "main.atto"
    assembly = root / "guest.s"
    driver = root / "driver.c"
    executable = root / "guest"
    driver.write_text('#include <stdint.h>\n#include <inttypes.h>\n#include <stdio.h>\nstruct outcome { int64_t value; uint64_t tag,effect; };\nextern void oresforge_entry_effect(struct outcome*);\nint main(void){struct outcome o={-1,UINT64_MAX,UINT64_MAX};oresforge_entry_effect(&o);return printf("%" PRId64 " %" PRIu64 " %" PRIu64 "\\n",o.value,o.tag,o.effect)<0;}\n')
    cases = []
    for a in points:
        for b in points:
            value = 0 if b == 0 else (abs(a) % abs(b)) * (-1 if a < 0 else 1)
            cases.append((f"Integer.rem(x, y)", a, b, f"{value} 0 {65538 if b == 0 else 0}\n"))
    cases += [("Integer.rem(x + 1, y)", (1 << 63)-1, 0, "0 0 65537\n"),
              ("Integer.rem(x, y) + 1", (1 << 63)-1, 0, "0 0 65538\n")]
    for expr, a, b, want in cases:
        source.write_text(f"fnc checked(int x, int y): int {{ return {expr}; }}\npub fnc main(): int {{ return checked({a}, {b}); }}\n")
        cmd = [compiler, "emit-call-asm", "x86_64", str(source)]
        code = run(cmd)
        if run(cmd) != code:
            raise RuntimeError("nondeterministic assembly")
        assembly.write_bytes(code)
        run(["cc","-std=c11","-Wall","-Wextra","-Werror",str(driver),str(assembly),"-o",str(executable)])
        if run([str(executable)]) != want.encode():
            raise RuntimeError(("native outcome", expr, a, b, want))
    negatives = [
        "fnc main():int{return Integer.rem(true,1);}",
        "fnc main():int{return Integer.rem(1);}",
        "fnc main():int{return Integer.rem(1,2,3);}",
        "fnc main():int{return Integer.mod(1,2);}",
        "fnc main():int{return Unknown.rem(1,2);}",
        "fnc main():int{return 7%3;}",
        "fnc main(int Integer):int{return Integer.rem(1,2);}",
        "fnc main():int{return Integer.rem(1,2);} fnc Integer():int{return 1;}",
    ]
    for text in negatives:
        source.write_text(text)
        p = invoke([compiler,"emit-call-asm","x86_64",str(source)])
        if p.returncode == 0 or p.stdout:
            raise RuntimeError(("invalid source admitted",text))
    print(f"FORGE_CANONICAL_REMAINDER_NATIVE_PASS cases={len(cases)} negatives={len(negatives)}")
