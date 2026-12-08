#!/usr/bin/env python3
"""Real compiler admission, not immutable-update execution."""
import pathlib
import subprocess
import sys
import tempfile

def main():
    exe = str(pathlib.Path(sys.argv[1]).resolve(strict=True))
    fixtures = pathlib.Path(__file__).resolve().parents[1] / "tests/with-ownership-v1"
    negative = [p.read_text() for p in sorted(fixtures.glob("*reject.atto"))]
    positive = [p.read_text() for p in sorted(fixtures.glob("*inert*.atto"))]
    positive.append((fixtures / "with-call-identifier.atto").read_text())
    assert len(negative) == 2 and len(positive) == 3
    negative += ["fnc main():int{return 42 with // trivia\n {x => 1};}",
                 "fnc main():int{return 42 with " + "/*"*128 + "*/"*128 + " {x => 1};}"]
    malformed = [("fnc main():int{return 42 with " + "/*"*129 + "*/"*129 + " {x => 1};}", "block comment nesting too deep"),
                 ("fnc main():int{return 42 with /* unfinished", "unterminated block comment")]
    cases = [(s,"WITH_BACKEND_UNSUPPORTED:") for s in negative] + malformed
    with tempfile.TemporaryDirectory(prefix="forge-with-") as tmp:
        for mode in ("run","run-runtime","run-calls","ir","ir-runtime","emit-asm","emit-runtime-asm","emit-call-asm"):
            for i,(source,expected) in enumerate(cases):
                p=pathlib.Path(tmp)/f"{mode}-{i}.atto"
                p.write_text(source)
                cmd=[exe,mode]+(["x86_64"] if mode.startswith("emit") else [])+[str(p)]
                result=subprocess.run(cmd,capture_output=True,text=True,timeout=15)
                if result.returncode==0 or result.stdout or expected not in result.stderr:
                    raise RuntimeError((mode,i,result.returncode,result.stdout,result.stderr))
        for mode in ("run","run-runtime","run-calls"):
            for i,source in enumerate(positive):
                p=pathlib.Path(tmp)/f"positive-{mode}-{i}.atto"
                p.write_text(source)
                result=subprocess.run([exe,mode,str(p)],capture_output=True,text=True,timeout=15)
                if result.returncode!=0 or result.stdout.strip()!="42" or result.stderr:
                    raise RuntimeError((mode,i,result.returncode,result.stdout,result.stderr))
    print("PASS: 48 negative and 9 positive contextual-with CLI checks")

if __name__=="__main__":
    if not __debug__:
        raise SystemExit("assertions required")
    main()
