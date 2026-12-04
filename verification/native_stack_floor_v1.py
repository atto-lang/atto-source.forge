#!/usr/bin/env python3
"""Execute compiler-emitted, guarded scalar guests on controlled Linux stacks."""
import argparse
import pathlib
import re
import shutil
import subprocess
import tempfile

DRIVER = r"""
#define _GNU_SOURCE
#include <pthread.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
struct outcome { int64_t value; uint64_t tag,effect; };
extern int oresforge_entry_stack_checked_v1(struct outcome*,uintptr_t);
extern int invoke_available(struct outcome*,uintptr_t);
static void require(int yes) { if(!yes) abort(); }
static void untouched(struct outcome r) {
  require(r.value==-99 && r.tag==123 && r.effect==456);
}
static void *worker(void *unused) {
  (void)unused;
  pthread_attr_t a;
  void *base=NULL; size_t size=0;
  require(pthread_getattr_np(pthread_self(),&a)==0);
  require(pthread_attr_getstack(&a,&base,&size)==0);
  require(pthread_attr_destroy(&a)==0);
  require(size>=65536 && (uintptr_t)base<=UINTPTR_MAX-size);
  uintptr_t floor=(uintptr_t)base+8192;
  uintptr_t sp;
  __asm__ volatile("mov %%rsp,%0":"=r"(sp));
  require(sp>floor && sp<(uintptr_t)base+size && sp-floor>REQUIRED+256);
  struct outcome r={-99,123,456};
  require(oresforge_entry_stack_checked_v1(&r,0)==1); untouched(r);
  require(oresforge_entry_stack_checked_v1(&r,UINTPTR_MAX)==1); untouched(r);
  require(oresforge_entry_stack_checked_v1(NULL,floor)==1);
  require(invoke_available(&r,REQUIRED-1)==1); untouched(r);
  require(invoke_available(&r,0)==1); untouched(r);
  // A deliberately larger trusted reserve leaves only 32 bytes at the
  // caller's current RSP, within the actual pthread stack mapping.
  require(oresforge_entry_stack_checked_v1(&r,sp-32)==1); untouched(r);
  require(invoke_available(&r,REQUIRED)==0);
  require(r.value==42 && r.tag==0 && r.effect==0);
  r=(struct outcome){-99,123,456};
  require(oresforge_entry_stack_checked_v1(&r,floor)==0);
  require(r.value==42 && r.tag==0 && r.effect==0);
  return NULL;
}
int main(void) {
  pthread_attr_t a; pthread_t t;
  require(pthread_attr_init(&a)==0);
  require(pthread_attr_setstacksize(&a,65536)==0);
  require(pthread_attr_setguardsize(&a,4096)==0);
  require(pthread_create(&t,&a,worker,NULL)==0);
  require(pthread_attr_destroy(&a)==0);
  require(pthread_join(t,NULL)==0);
  puts("STACK_FLOOR_EXECUTED");
}
"""
# Tail-jump preserves the exact incoming RSP and the original return address.
# This is a boundary oracle, not a mechanism for deriving a real stack floor.
TRAMPOLINE = """
.text
.globl invoke_available
.type invoke_available,@function
invoke_available:
  movq %rsp,%rax
  subq %rsi,%rax
  movq %rax,%rsi
  jmp oresforge_entry_stack_checked_v1
.section .note.GNU-stack,"",@progbits
"""

def run(args):
    return subprocess.run(args, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE, timeout=30, check=False)

def require(ok, detail):
    if not ok:
        raise RuntimeError(detail)

def main():
    p=argparse.ArgumentParser()
    p.add_argument("--compiler", required=True)
    args=p.parse_args()
    cc=shutil.which("cc")
    require(cc is not None, "C compiler required")
    compiler=str(pathlib.Path(args.compiler).resolve())
    with tempfile.TemporaryDirectory() as tmp:
        root=pathlib.Path(tmp)
        src=root/"guest.atto"
        asm=root/"guest.S"
        driver=root/"driver.c"
        trampoline=root/"trampoline.S"
        trampoline.write_text(TRAMPOLINE)
        executions=0
        for label, text in [
            ("leaf","fnc main():int{return 42;}"),
            ("recursive","fnc f(int n):int{if n eq 0 then return 42; fi return f(n-1);} fnc main():int{return f(126);}"),
        ]:
            src.write_text(text)
            emitted=run([compiler,"emit-stack-guarded-call-asm-v1","x86_64",str(src)])
            require(emitted.returncode==0,(label,emitted.stderr))
            assembly=emitted.stdout.decode()
            require(re.findall(r"(?m)^\.globl (\S+)$",assembly)==["oresforge_entry_stack_checked_v1"],"unguarded public symbol")
            match=re.search(r"cmpq \$(\d+), %rax\n  jb \.Lores_stack_denied",assembly)
            require(match is not None,"missing stack guard")
            required=int(match.group(1))
            require(required==({"leaf":128,"recursive":20472}[label]),(label,required))
            asm.write_text(assembly)
            driver.write_text("#define REQUIRED "+str(required)+"\n"+DRIVER)
            for opt in ["-O0","-O2"]:
                exe=root/"guest"
                built=run([cc,opt,"-std=gnu11","-Wall","-Wextra","-Werror","-pthread",str(driver),str(asm),str(trampoline),"-o",str(exe)])
                require(built.returncode==0,built.stderr)
                result=run([str(exe)])
                require(result.returncode==0 and result.stdout==b"STACK_FLOOR_EXECUTED\n",(label,opt,result.returncode,result.stderr))
                executions+=1
        for source,diagnostic in [
            ("fnc main(int x):int{return x;}",b"E_FORGE_STACK_PROFILE"),
            ("fnc main():bool{return true;}",b"Boolean entry requires explicit int adapter in this profile"),
            ("fnc main():Option<int>{return Some(1);}",b"E_FORGE_STACK_PROFILE"),
        ]:
            src.write_text(source)
            denied=run([compiler,"emit-stack-guarded-call-asm-v1","x86_64",str(src)])
            require(denied.returncode!=0 and denied.stdout==b"" and diagnostic in denied.stderr,denied)
        src.write_text("fnc main():int{return 42;}")
        denied=run([compiler,"emit-stack-guarded-call-asm-v1","aarch64",str(src)])
        require(denied.returncode!=0 and denied.stdout==b"" and b"E_FORGE_STACK_PROFILE" in denied.stderr,denied)
        require(executions==4,"missing execution")
        print("FORGE_STACK_FLOOR_PASS native_executions=4 boundary_denials=24 profile_denials=4")
if __name__=="__main__":
    main()
