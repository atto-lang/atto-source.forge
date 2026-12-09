#!/usr/bin/env python3
"""Compile, assemble, link and execute a restricted actor leaf, not define actor."""
from pathlib import Path
import subprocess
from actor_native_artifact import verify_native_scalar_artifact, check_mutations
import sys
import tempfile

def require(ok, *details):
    if not ok:
        raise RuntimeError(repr(details))

def run(cmd):
    return subprocess.run(cmd,capture_output=True,text=True,timeout=60)

compiler,cxx=sys.argv[1:3]
root=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as td:
    work=Path(td)
    source=work/"guest.atto"
    source.write_text("fnc main(a:int,b:int,c:int,d:int):int{return a-b+c*d;}")
    result=run([compiler,"emit-actor-leaf-asm","x86_64",str(source)])
    require(result.returncode==0 and not result.stderr,"compile",result.stderr)
    require(result.stdout.count("call oresforge_actor_admit_work@PLT")==1,"missing unique admission call")
    ir=run([compiler,"ir-runtime",str(source)])
    require(ir.returncode==0 and not ir.stderr,"ir",ir.stderr)
    verify_native_scalar_artifact(ir.stdout,result.stdout,False)
    print(f"ARTIFACT_MUTATIONS_DENIED={check_mutations(ir.stdout,result.stdout,False)}")
    asm=work/"guest.s"; asm.write_text(result.stdout)
    linked=run([cxx,"-std=c++20","-O2","-Wall","-Wextra","-Werror","-UNDEBUG",
                "-I"+str(root),str(root/"verification/actor_native_leaf_host.cpp"),str(asm),
                "-pthread","-o",str(work/"guest")])
    require(linked.returncode==0,"link",linked.stderr)
    executed=run([str(work/"guest")])
    require(executed.returncode==0 and executed.stdout=="FORGE_ACTOR_NATIVE_LEAF_PASS\n",
            "guest",executed.returncode,executed.stdout,executed.stderr)
    for body,arch,diagnostic in [
        ("fnc main(a:int):int{return a/2;}","x86_64","FORGE_CHECKED_DIVISION_BACKEND_UNSUPPORTED"),
        ("fnc main():int{return 42;}","arm64","requires x86_64"),
        ("fnc main(a:int):int{return "+ "+".join(["a"]+[str(i) for i in range(1,81)])+";}","x86_64","128-work"),
    ]:
        source.write_text(body)
        denied=run([compiler,"emit-actor-leaf-asm",arch,str(source)])
        require(denied.returncode==1 and denied.stdout=="" and diagnostic in denied.stderr,
                "rejection",denied.returncode,denied.stdout,denied.stderr)
    print(executed.stdout,end="")
