#!/usr/bin/env python3
"""Only the scalar IR lane is unsupported; preserve tagged native callable ABI."""
import pathlib, subprocess, sys
exe=str(pathlib.Path(sys.argv[1]).resolve(strict=True))
root=pathlib.Path(__file__).with_name("fixtures")/"trap-sum-v1"
def run(mode, source):
    command=[exe,mode]+(["x86_64"] if mode.startswith("emit") else [])+[str(source)]
    return subprocess.run(command,capture_output=True,text=True,timeout=15)
def require(ok, evidence):
    if not ok: raise RuntimeError(repr(evidence))
cases=sorted(root.glob("*.atto"))
require(len(cases)==12,("fixture count",len(cases)))
for f in cases:
    positive=f.name in ("comment-control.atto","scalar-control.atto")
    for mode in ("run","ir","emit-asm","emit-actor-leaf-asm","emit-actor-blocks-asm"):
        p=run(mode,f)
        if positive:
            require(p.returncode==0 and not p.stderr and p.stdout.strip() and (mode!="run" or p.stdout.strip()=="42"),(f.name,mode,p))
        else:
            require(p.returncode==1 and not p.stdout and "Option/Result/trap requires verified tagged-sum lowering" in p.stderr,(f.name,mode,p))
print("PASS 50 scalar-lane denials and 10 arithmetic controls; tagged callable lane tested separately")
