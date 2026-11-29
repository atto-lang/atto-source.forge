"""Real Forge compiler CLI and independent source-digest reference."""
import hashlib
import json
import pathlib
import subprocess
import sys
import tempfile

compiler = str(pathlib.Path(sys.argv[1]).resolve())
chain = b"fnc increment(int input): int { return input + 1; }\nfnc twice(int input): int { return input + input; }\nfnc main(): int { return twice(increment(10)); }\n"
digest = "0f1e58f6498709a43f27e086211ab9cf9290ea8b01ec2c7678326669c1472ea6"
if not hashlib.sha256(chain).hexdigest() == digest: raise RuntimeError('canonical source digest drift')

def run(*args):
    return subprocess.run([compiler,*map(str,args)],capture_output=True,timeout=30)

with tempfile.TemporaryDirectory() as tmp:
    source = pathlib.Path(tmp)/"main.atto"
    source.write_bytes(chain)
    ordinary = run("emit-call-asm","x86_64",source)
    assert ordinary.returncode == 0 and ordinary.stdout, ordinary.stderr
    indexed = run("--index-facts-v1",source,"src/scalar_chain.atto")
    assert indexed.returncode == 0, indexed.stderr
    head,*records = [json.loads(line) for line in indexed.stdout.splitlines()]
    assert head["schema"] == "atto-index-facts-v1" and head["compiler"] == "atto-source.forge"
    assert head["unit"] == "src/scalar_chain.atto" and head["source_sha256"] == digest
    assert head["outcome"] == "accepted" and head["precision"] == "none"
    fs = [x for x in records if x["kind"] == "function"]
    ps = [x for x in records if x["kind"] == "binding"]
    assert len(records) == 5
    assert [(x["id"],x["qname"],x["arity"],x["owner"],x["ret"],x["suspends"]) for x in fs] == [
        ("increment/1","increment",1,"top","int",False),
        ("twice/1","twice",1,"top","int",False),("main/0","main",0,"top","int",False)]
    assert all(x["coverage"] == "partial" and x["gaps"] and x["rejected"] is None for x in fs)
    assert [(x["id"],x["fn"],x["name"],x["type"],x["param_index"],x["mutable"],x["role"]) for x in ps] == [
        ("increment/1#input@0","increment/1","input","int",0,False,"param"),
        ("twice/1#input@0","twice/1","input","int",0,False,"param")]
    assert indexed.stdout == run("--index-facts-v1",source,"src/scalar_chain.atto").stdout
    assert ordinary.stdout == run("emit-call-asm","x86_64",source).stdout
    for unit in ["main.ores", "logical", "src/日本😀", 'src/a"b', "src/a b", "é"*510+".atto", "x"*4096]:
        accepted=run("--index-facts-v1",source,unit)
        if accepted.returncode != 0 or json.loads(accepted.stdout.splitlines()[0])["unit"] != unit:
            raise RuntimeError(("lossless logical unit",unit,accepted.stderr))
    for unit in ["../main.atto","/main.atto","src//main.atto","src/a:b.atto","a\\b.atto","","src/.","src/..","src/\u0085"]:
        rejected=run("--index-facts-v1",source,unit)
        assert rejected.returncode != 0 and not rejected.stdout, unit
    for bad in [
        b"fnc hidden(): int { return missing; } fnc main(): int { return 0; }",
        b"use namespace demo; fnc main(): int { return 0; }",
        b"fnc main(int x): int { return x; }",
        b"fnc main(): int { return missing(1); }",
        b"fnc f(int x): int { return x; } fnc f(int y): int { return y; } fnc main(): int { return 0; }",
        b"\xef\xbb\xbf"+chain,chain+b"\x00",chain+b"\xff"
    ]:
        source.write_bytes(bad)
        rejected=run("--index-facts-v1",source,"main.atto")
        assert rejected.returncode != 0 and not rejected.stdout, bad
    # Hash block/padding boundaries using independently generated comments
    # on a compiler-accepted scalar program; no source metadata guessed.
    for n in list(range(131))+[255,256,257,511,512,513,1024,4096,65536]:
        raw=b"//"+b"x"*n+b"\n"+chain
        source.write_bytes(raw)
        out=run("--index-facts-v1",source,"main.atto")
        assert out.returncode == 0, (n,out.stderr)
        assert json.loads(out.stdout.splitlines()[0])["source_sha256"] == hashlib.sha256(raw).hexdigest()
print("FORGE_INDEX_DECLARATIONS_V1_PARTIAL_PASS")
