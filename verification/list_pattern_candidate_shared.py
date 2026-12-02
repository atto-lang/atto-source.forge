#!/usr/bin/env python3
"""Execute shared Rust source fixtures through the isolated Forge candidate."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile

p=argparse.ArgumentParser()
p.add_argument("--driver",required=True,type=Path)
p.add_argument("--cxx",required=True)
p.add_argument("--production-cli",action="store_true")
a=p.parse_args()
driver=str(a.driver.resolve())
root=Path(__file__).resolve().parent.parent
manifest=json.loads((root/"fixtures/list-pattern-guest/manifest.json").read_text())
def run(args,timeout=30):
    return subprocess.run(args,capture_output=True,timeout=timeout)
with tempfile.TemporaryDirectory(prefix="forge-pattern-parity-") as d:
    tmp=Path(d)
    for item in manifest["fixtures"]:
        name=item["name"]
        source=root/"fixtures/list-pattern-guest"/(name+".atto")
        data=source.read_bytes()
        blob=hashlib.sha1(b"blob "+str(len(data)).encode()+b"\0"+data).hexdigest()
        if blob!=item["blob"]:
            raise RuntimeError((name,"fixture drift",blob))
        cpp=tmp/(name+".cpp")
        exe=tmp/name
        if a.production_cli:
            checked=run([driver,"--check","--list-pattern-v1",str(source)])
            if (checked.returncode,checked.stdout,checked.stderr)!=(0,b"",b""):
                raise RuntimeError((name,"check",checked))
            emitted=run([driver,"--list-pattern-v1",str(source),"-o",str(cpp)])
            if (emitted.returncode,emitted.stdout,emitted.stderr)!=(0,b"",b"") or not cpp.is_file():
                raise RuntimeError((name,"CLI emission",emitted))
            if b"std::array<atto::forge::i64" not in cpp.read_bytes():
                raise RuntimeError((name,"missing native storage"))
        else:
            emitted=run([driver,str(source)])
            if emitted.returncode or emitted.stderr or b"std::array<atto::forge::i64" not in emitted.stdout:
                raise RuntimeError((name,"emission",emitted))
            cpp.write_bytes(emitted.stdout)
        built=run([a.cxx,"-std=c++20","-Wall","-Wextra","-Werror","-pedantic","-I"+str(root/"include"),str(cpp),"-o",str(exe)])
        if built.returncode:
            raise RuntimeError((name,"native build",built))
        result=run([str(exe)])
        expected=(item["exit"],item["stdout"].encode(),item["stderr"].encode())
        if (result.returncode,result.stdout,result.stderr)!=expected:
            raise RuntimeError((name,"native mismatch",result,expected))
        print("SHARED_PATTERN_GUEST_PASS",name,blob)
    print("SHARED_PATTERN_GUESTS_PASS",len(manifest["fixtures"]))
    # Same eleven counted scalar cases as Rust #974, compiled to native
    # C++ and executed in both isolated and explicit production CLI lanes.
    repeats=[
        ([7,7,8],"...(2 of 7, 1 of int)",42),
        ([7,8,7],"...(2 of 7, 1 of int)",9),
        ([0,7,7,8], "..., ...(2 of 7), ...",42),
        ([0,7,8,7], "..., ...(2 of 7), ...",9),
        ([7,7,8,0],"...(2 of 7, 1 of int)",9),
        ([7,7,8],"...(0 of int), ...(3 of _)",42),
        ([],"...(0 of int)",42),
        ([1],"...(0 of int)",9),
        ([1,2,3],"...(3 of is int)",42),
        ([1]*16,"...(16 of int)",42),
        ([1]*17,"...(16 of int)",9),
    ]
    for i,(values,pattern,expected) in enumerate(repeats):
        src=tmp/("counted-"+str(i)+".atto")
        cpp=src.with_suffix(".cpp");exe=src.with_suffix(".exe")
        src.write_text("pub fnc main(): int { val items: List<int> = List.of("+
          ", ".join(map(str,values))+"); return match<int> items over on List.of("+
          pattern+") -> 42, on _ -> 9 end; }")
        if a.production_cli:
            checked=run([driver,"--check","--list-pattern-v1",str(src)])
            if (checked.returncode,checked.stdout,checked.stderr)!=(0,b"",b""):
                raise RuntimeError(("counted check",i,checked))
            emitted=run([driver,"--list-pattern-v1",str(src),"-o",str(cpp)])
            if (emitted.returncode,emitted.stdout,emitted.stderr)!=(0,b"",b"") or not cpp.is_file():
                raise RuntimeError(("counted emit",i,emitted))
        else:
            emitted=run([driver,str(src)])
            if emitted.returncode or emitted.stderr:
                raise RuntimeError(("counted isolated emit",i,emitted))
            cpp.write_bytes(emitted.stdout)
        built=run([a.cxx,"-std=c++20","-Wall","-Wextra","-Werror","-pedantic",
                   "-I"+str(root/"include"),str(cpp),"-o",str(exe)])
        if built.returncode: raise RuntimeError(("counted native compile",i,built))
        result=run([str(exe)])
        if (result.returncode,result.stdout,result.stderr)!=(0,(str(expected)+"\n").encode(),b""):
            raise RuntimeError(("counted guest mismatch",i,result))
    print("FORGE_COUNTED_PATTERN_GUEST_PASS",len(repeats),"production",a.production_cli)
    if a.production_cli:
        base=(root/"fixtures/list-pattern-guest/list-pattern-rest-60.atto").read_text()
        cases=[
            ("duplicate",base.replace("as val b","as val a"),"E_PATTERN_BINDING"),
            ("unbound",base.replace("a + b + c","a + missing + c"),"E_PATTERN_BINDING"),
            ("wrong-type",base.replace("is int as val b","is bool as val b"),"E_UNSUPPORTED"),
            ("trailing-comma",base.replace("40, 50)","40, 50,)"),"E_PATTERN_SOURCE"),
            ("adjacent-rest",base.replace("..., is int","..., ..., is int",1),"E_PATTERN_SOURCE"),
            ("reserved",base.replace("as val a","as val unsafe"),"E_RESERVED"),
            ("reserved-set",base.replace("as val a","as val set"),"E_RESERVED"),
            ("capture-escape",base.replace("on _ -> 0","on _ -> a"),"E_PATTERN_BINDING"),
            ("interior-rest",base.replace("as val b, is int","as val b, ..., is int"),"E_UNSUPPORTED"),
            ("repeat-zero-type",base.replace("...", "...(0 of bool)",1),"E_UNSUPPORTED"),
            ("repeat-zero-capture",base.replace("...", "...(0 of int as val x)",1),"E_PATTERN_BINDING"),
            ("repeat-budget",base.replace("...", "...(17 of int)",1),"E_PATTERN_BUDGET"),
            ("repeat-negative",base.replace("...", "...(-1 of int)",1),"E_PATTERN_SOURCE"),
            ("repeat-nested",base.replace("...", "...(1 of ...)",1),"E_UNSUPPORTED"),
            ("budget",base.replace("10, 20, 30, 40, 50",", ".join(map(str,range(33)))),"E_PATTERN_BUDGET"),
            ("unsupported-profile","fnc main():int {return 42;}","E_UNSUPPORTED"),
        ]
        for name,source,diagnostic in cases:
            src=tmp/(name+".atto");src.write_text(source)
            out=tmp/(name+".cpp")
            for mode in ("check","fresh","existing"):
                if mode=="existing": out.write_bytes(b"KEEP")
                args=[driver,"--check","--list-pattern-v1",str(src)] if mode=="check" else [driver,"--list-pattern-v1",str(src),"-o",str(out)]
                result=run(args)
                if result.returncode!=2 or result.stdout or not result.stderr.startswith((diagnostic+" byte=").encode()):
                    raise RuntimeError((name,mode,result))
                if (mode=="existing" and out.read_bytes()!=b"KEEP") or (mode!="existing" and out.exists()) or Path(str(out)+".part").exists():
                    raise RuntimeError((name,mode,"publication changed"))
            print("PATTERN_CLI_REJECT_PASS",name)
        # Strict mode must not accept the opt-in List profile.
        src=root/"fixtures/list-pattern-guest/list-pattern-rest-60.atto"
        out=tmp/"strict.cpp"
        result=run([driver,"--verify=strict",str(src),"-o",str(out)])
        if result.returncode!=2 or out.exists() or Path(str(out)+".part").exists():
            raise RuntimeError(("strict isolation",result))
        print("PATTERN_CLI_ADMISSION_PASS negatives="+str(len(cases))+" strict_isolation=1")
