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
    assert len(fs)+len(ps) == 5
    assert all(r['kind']=='binding' for r in records if r.get('fn')=='main/0'), 'nested call leaked body prefix'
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
    # The declaration profile cannot represent Boolean parameter types as int.
    # Reject the entire stream even if the Boolean function is dormant.
    for unsupported in [
        b"fnc f(bool flag): int { return 42; } fnc main(): int { return 0; }",
        b"fnc f(int x, bool flag): int { return x; } fnc main(): int { return 0; }",
    ]:
        source.write_bytes(unsupported)
        rejected=run("--index-facts-v1",source,"main.atto")
        if rejected.returncode == 0 or rejected.stdout:
            raise RuntimeError(("Boolean parameter declaration leaked facts",unsupported,rejected.stdout,rejected.stderr))
    print("FORGE_INDEX_BOOL_PARAMETER_DENIALS=2")
    # Hash block/padding boundaries using independently generated comments
    # on a compiler-accepted scalar program; no source metadata guessed.
    for n in list(range(131))+[255,256,257,511,512,513,1024,4096,65536]:
        raw=b"//"+b"x"*n+b"\n"+chain
        source.write_bytes(raw)
        out=run("--index-facts-v1",source,"main.atto")
        assert out.returncode == 0, (n,out.stderr)
        assert json.loads(out.stdout.splitlines()[0])["source_sha256"] == hashlib.sha256(raw).hexdigest()
print("FORGE_INDEX_DECLARATIONS_V1_PARTIAL_PASS")

with tempfile.TemporaryDirectory() as tmp:
    source=pathlib.Path(tmp)/"graph.atto"
    source.write_text("fnc subtract(int a,int b):int{return a-b;} fnc relay(int x,int y):int{return subtract(y,x+y+x);} fnc main():int{return relay(3,8);}",encoding="utf-8")
    before=run("emit-call-asm","x86_64",source)
    assert before.returncode==0,before.stderr
    result=run("--index-facts-v1",source,"logical")
    assert result.returncode==0,result.stderr
    rows=[json.loads(line) for line in result.stdout.splitlines()]
    call=next(r for r in rows if r["kind"]=="call" and r["fn"]=="relay/2")
    assert call["callee"]=="subtract/2" and call["certainty"]=="EXACT"
    assert call["args"]==[{"reads":["relay/2#y@0"],"direct":True},{"reads":["relay/2#x@0","relay/2#y@0"],"direct":False}]
    assert sum(r["kind"]=="ref" and r["fn"]=="relay/2" for r in rows)==4
    assert sorted((r["dst"],r["src"],r["rel"]) for r in rows if r["kind"]=="flow" and r["fn"]=="relay/2")==sorted([
        ("subtract/2#param0","relay/2#y@0","PASSED_AS"),
        ("subtract/2#param1","relay/2#x@0","PASSED_DERIVED"),
        ("subtract/2#param1","relay/2#y@0","PASSED_DERIVED"),
        ("relay/2#return","subtract/2#return","RETURNED_FROM")])
    assert before.stdout==run("emit-call-asm","x86_64",source).stdout
    source.write_text("fnc f(int a,int b):int{return a-b;} fnc g(int x):int{return f(x,f(x,1));} fnc main():int{return g(4);}",encoding="utf-8")
    result=run("--index-facts-v1",source,"logical")
    assert result.returncode==0,result.stderr
    rows=[json.loads(line) for line in result.stdout.splitlines()]
    assert "body-not-exported" in next(r for r in rows if r["kind"]=="function" and r["id"]=="g/1")["gaps"]
    assert all(r["kind"]=="binding" for r in rows if r.get("fn")=="g/1")
print("FORGE_INDEX_SCALAR_BODY_V1_PASS")

with tempfile.TemporaryDirectory() as tmp:
    source=pathlib.Path(tmp)/"local.atto"
    source.write_text("fnc main(): int { val int x = 10; val int y = x + x; return y; }\n",encoding="utf-8")
    before=run("emit-call-asm","x86_64",source)
    if before.returncode: raise RuntimeError(before.stderr)
    out=run("--index-facts-v1",source,"logical")
    if out.returncode: raise RuntimeError(out.stderr)
    rows=[json.loads(line) for line in out.stdout.splitlines()]
    body=rows[2:]
    if len(body)!=9: raise RuntimeError(body)
    if sum(r["kind"]=="ref" and r["binding"]=="main/0#x@0" and r["access"]=="read" for r in body)!=2: raise RuntimeError(body)
    if [(r["dst"],r["src"],r["rel"]) for r in body if r["kind"]=="flow"] != [("main/0#y@0","main/0#x@0","DERIVED_FROM"),("main/0#return","main/0#y@0","COPIED_FROM")]: raise RuntimeError(body)
    if before.stdout!=run("emit-call-asm","x86_64",source).stdout: raise RuntimeError("assembly changed")
    if out.stdout!=run("--index-facts-v1",source,"logical").stdout: raise RuntimeError("nondeterministic facts")
    # A late unsupported conditional must not leak earlier local facts.
    source.write_text("fnc main(): int { val int x = 10; return if true then x else 2 fi; }",encoding="utf-8")
    out=run("--index-facts-v1",source,"logical")
    if out.returncode==0:
        rows=[json.loads(line) for line in out.stdout.splitlines()]
        if len(rows)!=2 or "body-not-exported" not in rows[1]["gaps"]: raise RuntimeError(rows)
    elif out.stdout: raise RuntimeError("denied source leaked facts")
print("FORGE_IMMUTABLE_LOCAL_LINEAGE_PASS")

# Mutable local binding lineage: checked parser, exact ordered facts and native
# assembly stability. A lexical version is not a distinct source binding.
with tempfile.TemporaryDirectory() as tmp:
    source=pathlib.Path(tmp)/"mutable.atto"
    cases=[
        ("fnc main(): int { let int x = 10; set x <- x + x; return x; }", [("x",True)], [("x","write"),("x","read"),("x","read"),("x","write"),("x","read")], [("x","x","DERIVED_FROM"),("return","x","COPIED_FROM")]),
        ("fnc main(): int { let int x = 10; val int y = x; set x <- y; return x; }", [("x",True),("y",False)], [("x","write"),("x","read"),("y","write"),("y","read"),("x","write"),("x","read")], [("y","x","COPIED_FROM"),("x","y","COPIED_FROM"),("return","x","COPIED_FROM")]),
    ]
    def require(ok,detail):
        if not ok: raise RuntimeError(detail)
    def key(n): return "main/0#return" if n=="return" else "main/0#"+n+"@0"
    for code,bindings,refs,flows in cases:
        source.write_bytes(code.encode())
        before=run("emit-call-asm","x86_64",source)
        require(before.returncode==0,before.stderr)
        result=run("--index-facts-v1",source,"logical")
        require(result.returncode==0,result.stderr)
        rows=[json.loads(line) for line in result.stdout.splitlines()]
        require(rows[0]["source_sha256"]==hashlib.sha256(code.encode()).hexdigest(),"source digest")
        body=rows[2:]
        require([(r["id"],r["name"],r["mutable"]) for r in body if r["kind"]=="binding"]==[(key(n),n,m) for n,m in bindings],body)
        require([(r["binding"],r["access"]) for r in body if r["kind"]=="ref"]==[(key(n),a) for n,a in refs],body)
        require([(r["dst"],r["src"],r["rel"]) for r in body if r["kind"]=="flow"]==[(key(d),key(s),rel) for d,s,rel in flows],body)
        require(len(body)==len(bindings)+len(refs)+len(flows),body)
        require(before.stdout==run("emit-call-asm","x86_64",source).stdout,"assembly changed")
        require(result.stdout==run("--index-facts-v1",source,"logical").stdout,"fact nondeterminism")
    for code in [
        "fnc main(): int { val int x = 1; set x <- 2; return x; }",
        "fnc main(): int { set x <- 1; return x; }",
        "fnc main(): int { let int x = x; return x; }",
        "fnc main(): int { let int x = 1; let int x = 2; return x; }",
    ]:
        source.write_text(code,encoding="utf-8")
        result=run("--index-facts-v1",source,"logical")
        require(result.returncode!=0 and not result.stdout,code)
print("FORGE_MUTABLE_LOCAL_LINEAGE_PASS")
