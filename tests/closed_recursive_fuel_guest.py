#!/usr/bin/env python3
"""Actual emitted C++ guests; not actor runtime or full source parity."""
import os, subprocess, tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
CXX=os.environ.get("CXX","g++")
OPT=os.environ.get("OPT","2")
if OPT not in ("0","2"): raise SystemExit("bad OPT")
FLAGS=["-std=c++20","-O"+OPT,"-Wall","-Wextra","-Werror","-fsanitize=undefined","-fno-sanitize-recover=all","-I"+str(ROOT/"include")]
cases={"one-exact":(0,"42\n",""),"one-short":(77,"","E_FUEL\n"),"pipeline-exact":(0,"42\n",""),"pipeline-short":(77,"","E_FUEL\n"),"binding-short":(77,"","E_FUEL\n"),"branch-fuel":(77,"","E_FUEL\n")}
with tempfile.TemporaryDirectory() as tmp:
    tmp=Path(tmp)
    emitter=tmp/"emitter"
    subprocess.run([CXX,*FLAGS,str(ROOT/"tests/closed_recursive_fuel_emit.cpp"),"-o",str(emitter)],check=True,timeout=120)
    subprocess.run([str(emitter),"invalid"],check=True,timeout=10)
    for name,expected in cases.items():
        src=tmp/(name+".cpp"); exe=tmp/name
        code=subprocess.check_output([str(emitter),name],timeout=10)
        if code!=subprocess.check_output([str(emitter),name],timeout=10): raise RuntimeError("nondeterministic output")
        src.write_bytes(code)
        subprocess.run([CXX,*FLAGS,str(src),"-o",str(exe)],check=True,timeout=120)
        r=subprocess.run([str(exe)],capture_output=True,text=True,timeout=10)
        if (r.returncode,r.stdout,r.stderr)!=expected: raise RuntimeError((name,r.returncode,r.stdout,r.stderr,expected))
        print("PASS",name)
    print("FORGE_RECURSIVE_FUEL_PASS cases=6")
