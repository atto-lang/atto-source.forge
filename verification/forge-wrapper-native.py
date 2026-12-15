import pathlib, subprocess, tempfile, sys
compiler=pathlib.Path(sys.argv[1]).resolve()
prefix="fnc target(int a,int b):int{return a-b;} fnc wrap(int x,int y):int{return target(x,y);}"
cases=[
    (prefix,"wrap(44,2)",1,42,0),
    (prefix,"wrap(9223372036854775807,0)",1,9223372036854775807,0),
    (prefix,"wrap(9223372036854775807,-1)",1,0,65537),
    (prefix,"wrap(0,target(9223372036854775807,-1))",1,0,65537),
    (prefix,"wrap(y:2,x:44)",0,42,0),
    (prefix.replace("target(x,y)","target(y,x)"),"wrap(2,44)",0,42,0),
    (prefix.replace("fnc wrap","pub fnc wrap"),"wrap(44,2)",0,42,0),
]
with tempfile.TemporaryDirectory() as d:
    root=pathlib.Path(d)
    for declarations,body,count,value,status in cases:
        source=root/"guest.atto"
        source.write_text(declarations+" pub fnc main():int{return "+body+";}\n")
        for opt in (False,True):
            cmd="emit-identity-wrapper-asm-v1" if opt else "emit-call-asm"
            run=subprocess.run([str(compiler),cmd,"x86_64",str(source)],capture_output=True,timeout=30)
            assert run.returncode==0,run.stderr
            assert run.stderr==(f"SCALAR_WRAPPER_ELISION_V1 count={count}\n".encode() if opt else b""),run.stderr
            assert run.stdout.count(b"call .Lores_fn_1\n")== (0 if opt and count else 1),run.stdout
            (root/"guest.s").write_bytes(run.stdout)
            (root/"driver.c").write_text(
                "#include <stdint.h>\n#include <assert.h>\n"
                "struct result{int64_t value;uint64_t status;};\n"
                "extern struct result oresforge_entry_checked(void);\n"
                f"int main(void){{struct result r=oresforge_entry_checked();assert(r.status=={status}ULL);"
                +(f"assert(r.value=={value}LL);" if status==0 else "")+"return 0;}\n")
            subprocess.run(["cc","-Wall","-Wextra","-Werror","driver.c","guest.s","-o","guest"],cwd=root,check=True,timeout=30)
            subprocess.run([str(root/"guest")],check=True,timeout=10)
    source.write_text("fnc f(int x):int{return f(x);} pub fnc main():int{return f(0);}\n")
    denied=subprocess.run([str(compiler),"emit-identity-wrapper-asm-v1","x86_64",str(source)],capture_output=True,timeout=30)
    assert denied.returncode!=0 and not denied.stdout and b"E_WRAPPER_PROFILE" in denied.stderr,denied
print("FORGE_WRAPPER_NATIVE_PASS guests=14 denials=1")
