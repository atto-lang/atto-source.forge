#!/usr/bin/env python3
"""Production source admission, not GPU execution or Task lowering."""
import json
import pathlib
import subprocess
import sys
import tempfile

def require(ok, evidence):
    if not ok:
        raise RuntimeError(repr(evidence))

def main():
    root = pathlib.Path(__file__).resolve().parents[1]
    def unique(pairs):
        out = {}
        for key, value in pairs:
            require(key not in out, ("duplicate fixture", key))
            out[key] = value
        return out
    corpus = json.loads((root/"contracts/v1/cpu-gpu-nb-unsupported-v1.json").read_text(), object_pairs_hook=unique)
    require(len(corpus)==10, "incomplete domain corpus")
    cases = list(corpus.values()) + [
        "fnc main():int{return quantum {42};}",
        "fnc main():int{return 42;} fnc cpu():int{return 0;}",
        "fnc main():int{return 42;} fnc helper(nb:int):int{return 0;}",
    ]
    exe = str(pathlib.Path(sys.argv[1]).resolve(strict=True))
    modes = ("run","ir","run-runtime","ir-runtime","run-calls","emit-asm","emit-runtime-asm","emit-call-asm","emit-actor-leaf-asm","emit-actor-blocks-asm")
    with tempfile.TemporaryDirectory() as temp:
        source=pathlib.Path(temp)/"source.atto"
        for mode in modes:
            cmd=[exe,mode]+(["x86_64"] if mode.startswith("emit") else [])+[str(source)]
            for program in cases:
                source.write_text(program)
                p=subprocess.run(cmd,capture_output=True,text=True,timeout=15)
                require(p.returncode!=0 and p.stdout=="" and "unsupported execution domain" in p.stderr
                        and "no implicit CPU fallback" in p.stderr,(mode,program,p.returncode,p.stdout,p.stderr))
            source.write_text("fnc main():int{return gpu_count(42);} fnc gpu_count(n:int):int{return n;} /* cpu gpu nb quantum */")
            p=subprocess.run(cmd,capture_output=True,text=True,timeout=15)
            require(p.returncode==0 and not p.stderr and bool(p.stdout.strip()),(mode,p.returncode,p.stdout,p.stderr))
            if mode.startswith("run"):
                require(p.stdout.strip()=="42",(mode,p.stdout))
    print(f"PASS: {len(cases)*len(modes)} negative and {len(modes)} positive compiler invocations")

if __name__=="__main__":
    main()
