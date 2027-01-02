#!/usr/bin/env python3
"""Measured native scalar ABI allocation traffic, Linux SysV x86-64 only.

Link instrumentation sees the listed C allocation functions; the guest
object must also have no unresolved external symbols. Not a general
runtime/GC proof, and not a measurement of compiler-host allocations.
"""
import argparse
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

CASES = (
    ("int", 0, "fnc div(a:int,b:int):int{return Integer.div_trunc(a,b);} fnc main(a:int,b:int):int{return div(a,b);}"),
    ("option", 1, "fnc div(a:int,b:int):Option<int>{return Some(Integer.div_trunc(a,b));} fnc main(a:int,b:int):Option<int>{return if a eq 0 then None else div(a,b) fi;}"),
    ("captured", 2, "fnc div(a:int,b:int):int{return Integer.div_trunc(a,b);} fnc main(a:int,b:int):Result<int,Error>{return trap! div(a,b);}"),
    ("escaping", 3, "fnc div(a:int,b:int):Result<int,Error>{return Ok(Integer.div_trunc(a,b));} fnc main(a:int,b:int):Result<int,Error>{return div(a,b);}"),
)
# Recursive helpers preserve the same outcomes, but exercise multiple physical
# native call frames and both normal and exceptional returns.
RECURSIVE = "fnc walk(n:int,a:int,b:int):int{return if n eq 0 then Integer.div_trunc(a,b) else walk(n-1,a,b) fi;} "
CASES += (
    ("recursive-int", 0, RECURSIVE + "fnc main(a:int,b:int):int{return walk(32,a,b);}"),
    ("recursive-option", 1, RECURSIVE + "fnc main(a:int,b:int):Option<int>{return if a eq 0 then None else Some(walk(32,a,b)) fi;}"),
    ("recursive-captured", 2, RECURSIVE + "fnc main(a:int,b:int):Result<int,Error>{return trap! walk(32,a,b);}"),
    ("recursive-escaping", 3, RECURSIVE + "fnc main(a:int,b:int):Result<int,Error>{return Ok(walk(32,a,b));}"),
)
WRAPS = ("malloc", "calloc", "realloc", "free", "aligned_alloc", "posix_memalign")
DRIVER = r"""
#define _POSIX_C_SOURCE 200112L
#include <stdint.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>
struct outcome { int64_t value; uint64_t tag, effect; };
_Static_assert(sizeof(struct outcome)==24 && offsetof(struct outcome,effect)==16,"outcome ABI");
extern void oresforge_entry_effect(struct outcome*,int64_t,int64_t);
static unsigned long count[6];
static int active;
extern void *__real_malloc(size_t);
extern void *__real_calloc(size_t,size_t);
extern void *__real_realloc(void*,size_t);
extern void __real_free(void*);
extern void *__real_aligned_alloc(size_t,size_t);
extern int __real_posix_memalign(void**,size_t,size_t);
void *__wrap_malloc(size_t n){if(active)++count[0];return __real_malloc(n);}
void *__wrap_calloc(size_t n,size_t s){if(active)++count[1];return __real_calloc(n,s);}
void *__wrap_realloc(void*p,size_t n){if(active)++count[2];return __real_realloc(p,n);}
void __wrap_free(void*p){if(active)++count[3];__real_free(p);}
void *__wrap_aligned_alloc(size_t a,size_t n){if(active)++count[4];return __real_aligned_alloc(a,n);}
int __wrap_posix_memalign(void**p,size_t a,size_t n){if(active)++count[5];return __real_posix_memalign(p,a,n);}
static int controls(void){
    active=1;
    void *p=malloc(32); if(!p)return 1;
    void *q=realloc(p,64); if(!q){free(p);return 1;} free(q);
    p=calloc(4,8);if(!p)return 1;free(p);
    p=aligned_alloc(16,32);if(!p)return 1;free(p);
    p=NULL;if(posix_memalign(&p,16,32)!=0||!p)return 1;free(p);
    active=0;
    const unsigned long want[]={1,1,1,4,1,1};
    for(size_t i=0;i<6;++i){if(count[i]!=want[i])return 1;count[i]=0;}
    return 0;
}
static struct outcome oracle(int64_t a,int64_t b){
    if(MODE==1 && a==0)return (struct outcome){0,0,0};
    uint64_t err=b==0?65538:(a==INT64_MIN&&b==-1?65537:0);
    if(err)return MODE==2?(struct outcome){0,err,0}:(struct outcome){0,0,err};
    return (struct outcome){a/b,MODE==1?1:0,0};
}
static const int64_t values[]={INT64_MIN,INT64_MIN+1,-9007199254740993LL,
    -4294967296LL,-3037000500LL,-42,-7,-3,-2,-1,0,1,2,3,7,42,
    3037000500LL,4294967296LL,9007199254740993LL,INT64_MAX-1,INT64_MAX};
int main(void){
    if(controls()){fputs("allocation positive controls failed\n",stderr);return 2;}
    const size_t n=sizeof(values)/sizeof(values[0]);
    unsigned long outcomes[5]={0};
    for(unsigned long i=0;i<500000;++i){
        const size_t k=i%(n*n);
        const int64_t a=values[k/n], b=values[k%n];
        const struct outcome want=oracle(a,b);
        struct outcome got={INT64_MIN,UINT64_MAX,UINT64_MAX};
        active=1;oresforge_entry_effect(&got,a,b);active=0;
        if(got.value!=want.value||got.tag!=want.tag||got.effect!=want.effect){
            fprintf(stderr,"outcome mismatch mode=%d case=%lu\n",MODE,i);return 3;
        }
        if(got.effect)++outcomes[0];
        else if(MODE==2&&got.tag)++outcomes[1];
        else if(MODE==1&&got.tag==0)++outcomes[2];
        else if(MODE==1)++outcomes[3];
        else ++outcomes[4];
    }
    for(size_t i=0;i<6;++i)if(count[i]){
        fprintf(stderr,"guest allocator traffic mode=%d slot=%zu count=%lu\n",MODE,i,count[i]);return 4;
    }
    if((MODE!=2&&!outcomes[0])||(MODE==2&&!outcomes[1])||
       (MODE==1&&(!outcomes[2]||!outcomes[3]))||(MODE!=1&&!outcomes[4]))return 5;
    printf("NATIVE_ABI_ALLOC_PASS mode=%d calls=500000 malloc=0 calloc=0 realloc=0 free=0 aligned_alloc=0 posix_memalign=0 controls=6 paths=%lu,%lu,%lu,%lu,%lu\n",
       MODE,outcomes[0],outcomes[1],outcomes[2],outcomes[3],outcomes[4]);
    return 0;
}
"""

def run(args, cwd):
    p = subprocess.run(args, cwd=cwd, capture_output=True, text=True, timeout=60)
    if p.returncode:
        raise RuntimeError((args, p.returncode, p.stdout, p.stderr))
    return p.stdout


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--compiler", required=True, type=Path)
    p.add_argument("--cc", default=os.environ.get("CC", "cc"))
    a = p.parse_args()
    compiler = str(a.compiler.resolve())
    cc = shlex.split(a.cc)
    with tempfile.TemporaryDirectory(prefix="forge-abi-alloc-") as d:
        root = Path(d)
        for name, mode, source in CASES:
            src = root / "entry.atto"
            src.write_text(source + "\n", encoding="utf-8")
            asm = run([compiler, "emit-call-asm", "x86_64", str(src)], root)
            (root / "guest.s").write_text(asm, encoding="ascii")
            run(cc + ["-c", "guest.s", "-o", "guest.o"], root)
            undefined = run(["nm", "-u", "guest.o"], root)
            if undefined.strip():
                raise RuntimeError(("unexpected external guest dependency", name, undefined))
            (root / "driver.c").write_text(DRIVER, encoding="ascii")
            for opt in ("0", "2"):
                run(cc + ["-std=c11", "-O"+opt, "-fno-builtin", "-Wall", "-Wextra", "-Werror",
                          "-DMODE="+str(mode)] +
                    ["-Wl,--wrap="+w for w in WRAPS] +
                    ["driver.c", "guest.o", "-o", "native"], root)
                result = run([str(root/"native")], root)
                if "NATIVE_ABI_ALLOC_PASS" not in result:
                    raise RuntimeError(("missing execution receipt", name, opt, result))
                print(name, "O"+opt, result.strip())
    print(f"FORGE_NATIVE_ABI_ALLOCATION_PASS calls={len(CASES)*2*500000} configurations={len(CASES)*2}")


if __name__ == "__main__":
    main()
