"""Same-path native rebuild and real guest execution around index queries."""
import hashlib
import json
import pathlib
import subprocess
import sys
import tempfile
from native_call_executable import build, execute, require

compiler=str(pathlib.Path(sys.argv[1]).resolve())
# Existing harness requires C, not a C++ front end. Locate the actual C compiler.
import shutil
cc=shutil.which("cc")
require(cc is not None,"missing native C compiler")
cases=[
    ("ordered","fnc pick(int a,int b):int{return a-b;}\nfnc main():int{return pick(50,8);}\n"),
    ("nested","fnc twice(int a):int{return a+a;}\nfnc inc(int a):int{return a+1;}\nfnc main():int{return twice(inc(20));}\n"),
]
with tempfile.TemporaryDirectory() as temp:
    root=pathlib.Path(temp)
    for name,source in cases:
        src,exe,assembly=build(compiler,cc,root,name,source,0)
        native=exe.read_bytes()
        require(native.startswith(b"\x7fELF"),"not native ELF")
        baseline=execute([str(exe)],root)
        require((baseline.returncode,baseline.stdout,baseline.stderr)==(0,b"42\n",b""),"baseline guest")
        for unit in ("logical","src/日本😀/e\u0301"):
            facts=execute([compiler,"--index-facts-v1",str(src),unit],root)
            cfg=execute([compiler,"--index-cfg-v1",str(src),unit],root)
            require(facts.returncode==cfg.returncode==0,(facts.stderr,cfg.stderr))
            a,b=json.loads(facts.stdout.splitlines()[0]),json.loads(cfg.stdout)
            require(a["unit"]==b["unit"]==unit,"unit")
            require(a["source_sha256"]==b["source_sha256"]==hashlib.sha256(source.encode()).hexdigest(),"source")
        rejected=execute([compiler,"--index-cfg-v1",str(src),"../bad"],root)
        require(rejected.returncode!=0 and not rejected.stdout,"invalid index receipt")
        exe.unlink()
        src,exe,again=build(compiler,cc,root,name,source,0)
        require(assembly==again and native==exe.read_bytes(),"index changed assembly or executable")
        require(src.read_bytes()==source.encode(),"source changed")
        observed=execute([str(exe)],root)
        require((observed.returncode,observed.stdout,observed.stderr)==(0,b"42\n",b""),"indexed guest")
    print("FORGE_INDEX_NATIVE_ELF_PASS pairs=2 guest_calls=4 index_identity_pairs=4 negative_controls=2")
