#!/usr/bin/env python3
"""Execute shared Rust source fixtures through the isolated Forge candidate."""
import argparse
import hashlib
import itertools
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
    # Independent ordered recursion, not the emitted suffix recurrence.
    def witness(pattern,values,i=0,j=0,capture=None):
        if i==len(pattern):
            return (capture,) if j==len(values) else None
        atom=pattern[i]
        if atom=="...":
            for k in range(j,len(values)+1):
                match=witness(pattern,values,i+1,k,capture)
                if match is not None: return match
            return None
        if j==len(values): return None
        if atom=="capture": return witness(pattern,values,i+1,j+1,values[j])
        return witness(pattern,values,i+1,j+1,capture) if values[j]==atom else None
    patterns=[("...",0,"...","capture","..."),("capture","...",0,"..."),("...",0,"...","capture")]
    matrix=[(list(values),pattern) for n in range(4)
            for values in itertools.product((-1,0,1),repeat=n) for pattern in patterns]
    matrix.extend([([0,-1,0,1],patterns[0]),([0,1]+[0]*30,patterns[0]),
                   ([1]*32,patterns[1]),([0]*31+[1],patterns[2])])
    for i,(values,pattern) in enumerate(matrix):
        selected=witness(pattern,values)
        expected=selected[0] if selected is not None and selected[0]>0 else 999
        pat=", ".join("is int as val selected" if x=="capture" else str(x) for x in pattern)
        src=tmp/("interior-"+str(i)+".atto");cpp=src.with_suffix(".cpp");exe=src.with_suffix(".exe")
        src.write_text("pub fnc main(): int { val items: List<int> = List.of("+
            ", ".join(map(str,values))+"); return match<int> items over on List.of("+
            pat+") when selected > 0 -> selected, on _ -> 999 end; }")
        if a.production_cli:
            checked=run([driver,"--check","--list-pattern-v1",str(src)])
            if (checked.returncode,checked.stdout,checked.stderr)!=(0,b"",b""):
                raise RuntimeError(("interior check",i,checked))
            emitted=run([driver,"--list-pattern-v1",str(src),"-o",str(cpp)])
            if (emitted.returncode,emitted.stdout,emitted.stderr)!=(0,b"",b"") or not cpp.is_file():
                raise RuntimeError(("interior emit",i,emitted))
        else:
            emitted=run([driver,str(src)])
            if emitted.returncode or emitted.stderr: raise RuntimeError(("interior isolated emit",i,emitted))
            cpp.write_bytes(emitted.stdout)
        if b"dp{}" not in cpp.read_bytes(): raise RuntimeError(("missing guest DP",i))
        built=run([a.cxx,"-std=c++20","-Wall","-Wextra","-Werror","-pedantic",
                   "-I"+str(root/"include"),str(cpp),"-o",str(exe)])
        if built.returncode: raise RuntimeError(("interior native build",i,built))
        result=run([str(exe)])
        if (result.returncode,result.stdout,result.stderr)!=(0,(str(expected)+"\n").encode(),b""):
            raise RuntimeError(("interior witness/guard",i,expected,result))
    print("FORGE_INTERIOR_DP_GUEST_PASS",len(matrix),"production",a.production_cli)
    tuples=[
        ("int,int,int","7,7,8","...(2 of 7), is int","42",42),
        ("int,int,int","7,8,7","...(2 of 7), is int","42",9),
        ("int,int","1,2","is int","42",9),
        ("int,int","1,2","is int, is int, is int","42",9),
        ("int,int","1,2","is int as val x, is int as val y","x + y",3),
        ("int","42,","is int as val x","x",42),
        ("","","...(0 of int)","42",42),
        ("int","1,","...(0 of int)","42",9),
        ("int,int","1,2","...(2 of int)","42",42),
    ]
    for i,(ty,values,pat,expr,expected) in enumerate(tuples):
        src=tmp/("tuple-"+str(i)+".atto");cpp=src.with_suffix(".cpp");exe=src.with_suffix(".exe")
        src.write_text("pub fnc main(): int { val items: Tuple<"+ty+"> = ("+
            values+"); return match<int> items over on Tuple.of("+pat+") -> "+
            expr+", on _ -> 9 end; }")
        if a.production_cli:
            checked=run([driver,"--check","--list-pattern-v1",str(src)])
            if (checked.returncode,checked.stdout,checked.stderr)!=(0,b"",b""):
                raise RuntimeError(("tuple check",i,checked))
            emitted=run([driver,"--list-pattern-v1",str(src),"-o",str(cpp)])
            if (emitted.returncode,emitted.stdout,emitted.stderr)!=(0,b"",b"") or not cpp.is_file():
                raise RuntimeError(("tuple emit",i,emitted))
        else:
            emitted=run([driver,str(src)])
            if emitted.returncode or emitted.stderr: raise RuntimeError(("tuple isolated emit",i,emitted))
            cpp.write_bytes(emitted.stdout)
        built=run([a.cxx,"-std=c++20","-Wall","-Wextra","-Werror","-pedantic",
                   "-I"+str(root/"include"),str(cpp),"-o",str(exe)])
        if built.returncode: raise RuntimeError(("tuple native build",i,built))
        result=run([str(exe)])
        if (result.returncode,result.stdout,result.stderr)!=(0,(str(expected)+"\n").encode(),b""):
            raise RuntimeError(("tuple mismatch",i,expected,result))
    print("FORGE_FIXED_INT_TUPLE_GUEST_PASS",len(tuples),"production",a.production_cli)
    typed=[
        ("int,bool","42,true","is int as val x, is bool as val flag","flag eq true","x",42),
        ("int,bool","42,false","is int as val x, is bool as val flag","flag eq true","x",9),
        ("bool,int","true,42","true, is int as val x","","x",42),
        ("bool,int","false,42","true, is int as val x","","x",9),
        ("bool,int","true,42","1, is int as val x","","x",9),
        ("int,int","1,42","true, is int as val x","","x",9),
        ("bool,int","true,42","is int, is int as val x","","x",9),
        ("bool,bool,int","true,false,42","...(2 of bool), is int as val x","","x",42),
        ("bool,int","true,42","...(2 of int)","","42",9),
        ("bool,int","false,42","...(0 of bool), false, is int as val x","","x",42),
        ("bool,int","false,42","is bool as val flag, is int as val x","flag neq true","x",42),
    ]
    for i,(ty,values,pat,guard,expr,expected) in enumerate(typed):
        src=tmp/("typed-tuple-"+str(i)+".atto");cpp=src.with_suffix(".cpp");exe=src.with_suffix(".exe")
        src.write_text("pub fnc main(): int { val items: Tuple<"+ty+"> = ("+values+
            "); return match<int> items over on Tuple.of("+pat+") "+
            ("when "+guard+" " if guard else "")+"-> "+expr+", on _ -> 9 end; }")
        if a.production_cli:
            checked=run([driver,"--check","--list-pattern-v1",str(src)])
            if (checked.returncode,checked.stdout,checked.stderr)!=(0,b"",b""):
                raise RuntimeError(("typed tuple check",i,checked))
            emitted=run([driver,"--list-pattern-v1",str(src),"-o",str(cpp)])
            if (emitted.returncode,emitted.stdout,emitted.stderr)!=(0,b"",b"") or not cpp.is_file():
                raise RuntimeError(("typed tuple emit",i,emitted))
        else:
            emitted=run([driver,str(src)])
            if emitted.returncode or emitted.stderr: raise RuntimeError(("typed tuple isolated emit",i,emitted))
            cpp.write_bytes(emitted.stdout)
        if b"std::array<" in cpp.read_bytes(): raise RuntimeError(("tuple collection storage",i))
        built=run([a.cxx,"-std=c++20","-Wall","-Wextra","-Werror","-pedantic",
                   "-I"+str(root/"include"),str(cpp),"-o",str(exe)])
        if built.returncode: raise RuntimeError(("typed tuple native build",i,built))
        result=run([str(exe)])
        if (result.returncode,result.stdout,result.stderr)!=(0,(str(expected)+"\n").encode(),b""):
            raise RuntimeError(("typed tuple mismatch",i,expected,result))
    print("FORGE_TYPED_SCALAR_TUPLE_GUEST_PASS",len(typed),"production",a.production_cli)
    if a.production_cli:
        base=(root/"fixtures/list-pattern-guest/list-pattern-rest-60.atto").read_text()
        tuple_base="pub fnc main(): int { val items: Tuple<int,int> = (7,7); return match<int> items over on Tuple.of(...(2 of 7)) -> 42, on _ -> 9 end; }"
        cases=[
            ("tuple-rest",tuple_base.replace("...(2 of 7)","..."),"E_PATTERN_SOURCE"),
            ("tuple-arity",tuple_base.replace("(7,7)","(7)"),"E_PATTERN_SOURCE"),
            ("tuple-singleton-comma",tuple_base.replace("Tuple<int,int>","Tuple<int>").replace("(7,7)","(7)"),"E_PATTERN_SOURCE"),
            ("tuple-repeat-capture",tuple_base.replace("...(2 of 7)","...(0 of int as val x)"),"E_PATTERN_BINDING"),
            ("tuple-nonscalar",tuple_base.replace("Tuple<int,int>","Tuple<int,string>"),"E_UNSUPPORTED"),
            ("tuple-declared-type",tuple_base.replace("Tuple<int,int>","Tuple<int,bool>"),"E_TYPE"),
            ("tuple-guard-type","pub fnc main(): int { val items: Tuple<bool> = (true,); return match<int> items over on Tuple.of(is bool as val flag) when flag eq 1 -> 42, on _ -> 9 end; }","E_TYPE"),
            ("tuple-guard-order","pub fnc main(): int { val items: Tuple<bool> = (true,); return match<int> items over on Tuple.of(is bool as val flag) when flag > true -> 42, on _ -> 9 end; }","E_TYPE"),
            ("tuple-bool-result","pub fnc main(): int { val items: Tuple<bool> = (true,); return match<int> items over on Tuple.of(is bool as val flag) -> flag, on _ -> 9 end; }","E_TYPE"),
            ("tuple-duplicate-cross-type","pub fnc main(): int { val items: Tuple<int,bool> = (42,true); return match<int> items over on Tuple.of(is int as val x, is bool as val x) -> 42, on _ -> 9 end; }","E_PATTERN_BINDING"),
            ("duplicate",base.replace("as val b","as val a"),"E_PATTERN_BINDING"),
            ("unbound",base.replace("a + b + c","a + missing + c"),"E_PATTERN_BINDING"),
            ("wrong-type",base.replace("is int as val b","is bool as val b"),"E_UNSUPPORTED"),
            ("trailing-comma",base.replace("40, 50)","40, 50,)"),"E_PATTERN_SOURCE"),
            ("adjacent-rest",base.replace("..., is int","..., ..., is int",1),"E_PATTERN_SOURCE"),
            ("reserved",base.replace("as val a","as val unsafe"),"E_RESERVED"),
            ("reserved-set",base.replace("as val a","as val set"),"E_RESERVED"),
            ("capture-escape",base.replace("on _ -> 0","on _ -> a"),"E_PATTERN_BINDING"),
            ("adjacent-interior-rest",base.replace("as val b, is int","as val b, ..., ..., is int"),"E_PATTERN_SOURCE"),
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
