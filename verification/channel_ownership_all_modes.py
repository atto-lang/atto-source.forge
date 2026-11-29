#!/usr/bin/env python3
"""No publication from unsupported channel ownership syntax in every CLI lane."""
import pathlib, subprocess, sys, tempfile
def require(ok, evidence):
    if not ok: raise RuntimeError(repr(evidence))
exe=str(pathlib.Path(sys.argv[1]).resolve(strict=True))
with tempfile.TemporaryDirectory() as tmp:
    source=pathlib.Path(tmp)/"main.atto"
    for mode in ("run","ir","run-runtime","ir-runtime","run-calls","emit-asm","emit-runtime-asm","emit-call-asm","emit-actor-leaf-asm","emit-actor-blocks-asm"):
        command=[exe,mode]+(["x86_64"] if mode.startswith("emit") else [])+[str(source)]
        source.write_text("fnc main():int{return 42;} /* copy! x >> sink */")
        p=subprocess.run(command,capture_output=True,text=True,timeout=15)
        require(p.returncode==0 and not p.stderr and p.stdout.strip() and (not mode.startswith("run") or p.stdout.strip()=="42"),(mode,p.returncode,p.stdout,p.stderr))
        for verb in ("copy!","copy!!","take!","share!","borrow!","borrow! mut"):
            for stmt in (f"{verb} x >> sink",f"sink << {verb} x"):
                source.write_text(f"fnc send(int x,int sink):int{{{stmt};return 42;}} pub fnc main():int{{return 42;}}")
                p=subprocess.run(command,capture_output=True,text=True,timeout=15)
                require(p.returncode==1 and not p.stdout and "oresforge:" in p.stderr,(mode,stmt,p.returncode,p.stdout,p.stderr))
                # This is an unsupported statement lane, not a typed channel proof.
print("PASS 120 no-output channel helper denials; 10 positive controls")
