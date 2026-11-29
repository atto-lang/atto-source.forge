#!/usr/bin/env python3
"""Scalar denial and native-call typed positive controls; no guest actor claim."""
import pathlib,subprocess,sys,tempfile
exe=str(pathlib.Path(sys.argv[1]).resolve(strict=True))
def require(ok,*evidence):
    if not ok: raise RuntimeError(repr(evidence))
with tempfile.TemporaryDirectory() as tmp:
    source=pathlib.Path(tmp)/"guest.atto"
    def run(mode,program,*args):
        source.write_text(program)
        cmd=[exe,mode]+(["x86_64"] if mode.startswith("emit") else [])+[str(source)]+list(args)
        return subprocess.run(cmd,capture_output=True,text=True,timeout=15)
    negatives=[
        "fnc main():int{return ifnot true then 42 else 7 fi;}",
        "fnc main():int{return unless true then 42 else 7 fi;}",
        "fnc ifnot():int{return 42;} fnc main():int{return 42;}",
        "fnc helper():int{return unless false then 42 else 7 fi;} fnc main():int{return 42;}",
        "fnc main():int{return unless;}",
    ]
    for mode in ("run","ir","run-runtime","ir-runtime","emit-asm","emit-runtime-asm","emit-actor-leaf-asm","emit-actor-blocks-asm"):
        for program in negatives:
            p=run(mode,program)
            require(p.returncode==1 and not p.stdout and "IFNOT_UNLESS_BACKEND_UNSUPPORTED" in p.stderr,mode,program,p)
        p=run(mode,"fnc unless_else():int{return 42;} fnc main():int{/* ifnot /* unless */ */ return unless_else();}")
        require(p.returncode==0 and not p.stderr and p.stdout.strip() and (not mode.startswith("run") or p.stdout.strip()=="42"),mode,p)
    for word in ("ifnot","unless"):
        program=f"fnc main(a:int):int{{return {word} a eq 0 then 42 else 7 fi;}}"
        for value,expected in (("0","7"),("1","42")):
            p=run("run-calls",program,value)
            require(p.returncode==0 and not p.stderr and p.stdout.strip()==expected,word,value,p)
        p=run("emit-call-asm",program)
        require(p.returncode==0 and not p.stderr and p.stdout.strip(),word,p)
print("PASS 40 scalar denials, 8 lexical controls and 6 native typed controls")
