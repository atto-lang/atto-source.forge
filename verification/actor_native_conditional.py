from pathlib import Path
import subprocess,sys,tempfile
def require(ok,*details):
    if not ok:raise RuntimeError(repr(details))
def run(cmd):
    return subprocess.run(cmd,capture_output=True,text=True,timeout=60)
compiler,cxx=sys.argv[1:3]
root=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as td:
    work=Path(td);src=work/"guest.atto";asm=work/"guest.s"
    src.write_text("fnc main(a:int,b:int):int { return if a < 0 then b*3 else 42 fi; }")
    p=run([compiler,"emit-actor-conditional-asm","x86_64",str(src)])
    require(p.returncode==0 and not p.stderr,"compile",p.stderr)
    asm.write_text(p.stdout)
    linked=run([cxx,"-std=c++20","-O2","-Wall","-Wextra","-Werror","-UNDEBUG",
                "-I"+str(root),str(root/"verification/actor_native_conditional_host.cpp"),str(asm),"-pthread","-o",str(work/"guest")])
    require(linked.returncode==0,"link",linked.stderr)
    executed=run([str(work/"guest")])
    require(executed.returncode==0 and executed.stdout=="FORGE_ACTOR_CONDITIONAL_PASS\n","execute",executed.stdout,executed.stderr,executed.returncode)
    for a,b,want in [(0,9223372036854775807,42),(-1,14,42),(-1,-3,-9)]:
        p=run([compiler,"run-calls",str(src),str(a),str(b)])
        require(p.returncode==0 and p.stdout.strip()==str(want),"oracle",p.stdout,p.stderr)
    for program,arch,diagnostic in [
        ("fnc main(a:int):int{return Integer.div_trunc(a,2);}","x86_64","unsupported opcode"),
        ("fnc main(a:int):int{return a/2;}","x86_64","E_INT_DIVISION"),
        ("fnc main():int{return 42;}","arm64","requires x86_64"),
        ("fnc main():int{return f();} fnc f():int{return 42;}","x86_64","one scalar function"),
    ]:
        src.write_text(program)
        p=run([compiler,"emit-actor-conditional-asm",arch,str(src)])
        require(p.returncode==1 and not p.stdout and diagnostic in p.stderr,"deny",p.stderr)
    print(executed.stdout,end="")
