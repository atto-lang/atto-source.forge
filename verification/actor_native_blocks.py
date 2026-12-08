#!/usr/bin/env python3
"""Actual linked AMD64 multi-block guest and differential admission oracle."""
from pathlib import Path
import re
from actor_native_artifact import verify_native_scalar_artifact, check_mutations
import subprocess
import sys
import tempfile

def require(ok,*details):
    if not ok: raise RuntimeError(repr(details))
def run(cmd):
    return subprocess.run(cmd,capture_output=True,text=True,timeout=90)
def balanced(xs):
    if len(xs)==1:return xs[0]
    n=len(xs)//2
    return "("+balanced(xs[:n])+"+"+balanced(xs[n:])+")"

compiler,cxx=sys.argv[1:3]
root=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as td:
    work=Path(td)
    source=work/"guest.atto"
    # All runtime-dependent work, no enormous parser nesting.
    source.write_text("fnc main(a:int,b:int,c:int,d:int):int{return (a-b+c*d)+"+
                      balanced(["1"]*320)+";}")
    ir=run([compiler,"ir-runtime",str(source)])
    require(ir.returncode==0 and not ir.stderr,"ir",ir.stderr)
    count=len(ir.stdout.strip().splitlines())
    require(512<count<=1024,"expected multi-dispatch program",count)
    result=run([compiler,"emit-actor-blocks-asm","x86_64",str(source)])
    require(result.returncode==0 and not result.stderr,"compile",result.stderr)
    weights=list(map(int,re.findall(r"movl \$(\d+), %esi\n  call oresforge_actor_admit_work@PLT",result.stdout)))
    require(weights==[128]*(count//128)+([count%128] if count%128 else []),"partition",weights,count)
    verify_native_scalar_artifact(ir.stdout,result.stdout,True)
    mutations=check_mutations(ir.stdout,result.stdout,True)
    print(f"ARTIFACT_MUTATIONS_DENIED={mutations} IR_COUNT={count}")
    asm=work/"guest.s";asm.write_text(result.stdout)
    linked=run([cxx,"-std=c++20","-O2","-Wall","-Wextra","-Werror","-UNDEBUG",
                "-DWORK_COUNT="+str(count),"-I"+str(root),
                str(root/"verification/actor_native_blocks_host.cpp"),str(asm),"-pthread","-o",str(work/"guest")])
    require(linked.returncode==0,"link",linked.stderr)
    executed=run([str(work/"guest")])
    require(executed.returncode==0 and executed.stdout=="FORGE_ACTOR_NATIVE_BLOCKS_PASS\n",
            "guest",executed.returncode,executed.stdout,executed.stderr)
    for args in [(1,2,3,4),(-4,-6,-2,5)]:
        expected=args[0]-args[1]+args[2]*args[3]+320
        actual=run([compiler,"run-runtime",str(source),*map(str,args)])
        require(actual.returncode==0 and actual.stdout.strip()==str(expected),"interpreter",actual.stdout,actual.stderr)
    source.write_text("fnc main(a:int):int{return a+"+balanced(["1"]*600)+";}")
    denied=run([compiler,"emit-actor-blocks-asm","x86_64",str(source)])
    require(denied.returncode==1 and not denied.stdout and "1024-work" in denied.stderr,"limit",denied.stderr)
    print(executed.stdout,end="")
