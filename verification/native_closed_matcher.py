#!/usr/bin/env python3
"""Real Forge assembly, native execution, and direct compiler rejection tests."""
import argparse, shutil, tempfile
from pathlib import Path
from native_call_executable import build, execute, require

def main():
    parser=argparse.ArgumentParser()
    parser.add_argument("--compiler",required=True)
    compiler=str(Path(parser.parse_args().compiler).resolve(strict=True))
    cc=shutil.which("cc")
    require(cc is not None,"native C linker required")
    lo,hi=-(1<<63),(1<<63)-1
    values=[*range(62),lo,hi]
    pred=" || ".join("x eq "+str(v) for v in values)
    desc="const Pattern p = match |x| -> "+pred+";"
    def root(defs,arms,subject="v"):
        return defs+" pub fnc main(int v): int { return match<int> "+subject+" over "+arms+" end; }"
    positives=0
    negatives=0
    with tempfile.TemporaryDirectory(prefix="atto-forge-matcher-") as tmp:
        folder=Path(tmp)
        for label,source,cases in [
            ("all64",root(desc,"p -> 42, _ -> 17"),[(v,42,0) for v in values]+[(-1,17,0),(62,17,0),(4294967296,17,0)]),
            ("indexed",root("const Pattern[] ps = [on 1,match |x| -> x eq 7 || x eq 4294967303];","ps[0] -> 17, ps[1] -> 42, _ -> 0"),[(1,17,0),(7,42,0),(4294967303,42,0),(9,0,0)]),
            ("lazy",root("const Pattern p = match |x| -> x eq 7;","p -> 42, _ -> Integer.div_trunc(1,v-6)","v+1"),[(6,42,0),(7,1,0),(hi,0,65537)]),
        ]:
            file,exe,asm=build(compiler,cc,folder,label,source,1)
            require(execute([compiler,"emit-call-asm","x86_64",str(file)],folder).stdout==asm.encode("ascii"),"assembly drift")
            for x,value,effect in cases:
                expected=f"{value} 0 {effect}\n".encode()
                for cmd in ([compiler,"run-effect-calls",str(file),str(x)],[str(exe),"--effect",str(x)]):
                    r=execute(cmd,folder)
                    require((r.returncode,r.stdout,r.stderr)==(0,expected,b""),label+str(x)+repr((r.returncode,r.stdout,r.stderr)))
                positives+=1
        for source,diag in [
            (root(desc.replace(";"," || x eq 62;"),"p -> 42, _ -> 0"),"matcher alternatives exceed 64"),
            (root("const Pattern p = match |x| -> x eq 5 || x eq 5;","p -> 42, _ -> 0"),"duplicate matcher"),
            (root("const Pattern p = match |x| -> y eq 5;","p -> 42, _ -> 0"),"own subject"),
            (root("const Pattern p = match |x| -> x eq y;","p -> 42, _ -> 0"),"closed scalar literal"),
            (root("const Pattern p = match |x| -> x eq 5 | | x eq 7;","p -> 42, _ -> 0"),"unexpected token"),
            (root(desc,"p -> 42, on 5 -> 0, _ -> 0"),"overlapping"),
            (root("const Pattern[] ps = [on 1];","ps[1] -> 42, _ -> 0"),"index out of range"),
            (root(desc,"p -> 42"),"unexpected token"),
            (root(desc,"p -> 42, _ -> 0","true"),"Boolean is not an int"),
        ]:
            file=folder/"reject.atto"
            file.write_text(source+"\n",encoding="utf8")
            r=execute([compiler,"emit-call-asm","x86_64",str(file)],folder)
            require(r.returncode==1 and not r.stdout and diag.encode() in r.stderr,repr((source,r.returncode,r.stderr)))
            negatives+=1
    require((positives,negatives)==(74,9),"incomplete corpus")
    print(f"FORGE_CLOSED_MATCHER_NATIVE_PASS positive={positives} negative={negatives}")
if __name__=="__main__":main()
