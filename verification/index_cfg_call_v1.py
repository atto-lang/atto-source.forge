"""Actual native compiler CLI, independent narrow call-lineage expectation."""
import hashlib
import json
import pathlib
import subprocess
import sys
import tempfile

def need(ok, message):
    if not ok:
        raise AssertionError(message)

with tempfile.TemporaryDirectory() as directory:
    path = pathlib.Path(directory) / "fixture.atto"
    def run(source, unit):
        path.write_bytes(source.encode("utf-8"))
        return subprocess.run([sys.argv[1], "--index-cfg-v1", str(path), unit],
                              capture_output=True, timeout=30)
    cases = 0
    for value in (0, 1, 42, 127, 2147483647, 9223372036854775807):
        for depth in range(4):
            expr = str(value)
            for _ in range(depth):
                expr = "identity(" + expr + ")"
            source = "fnc identity(int input): int { return input; }\nfnc main(): int { return " + expr + "; }\n"
            unit = "src/共通.atto"
            r = run(source, unit)
            need(r.returncode == 0 and not r.stderr, r.stderr)
            doc = json.loads(r.stdout)
            need(doc["schema"] == "atto-index-scalar-cfg-v1" and doc["producer"] == "atto-source.forge", doc)
            need(doc["unit"] == unit and doc["source_sha256"] == hashlib.sha256(source.encode()).hexdigest(), doc)
            expected_identity = {"name":"identity","ret":"int","entry":"b0","params":["int"],"blocks":[{"id":"b0","params":[],"ops":[{"id":0,"type":"int","op":"Argument","integer":"0"}],"term":{"op":"return","value":0}}]}
            ops = [{"id":0,"type":"int","op":"ConstantI64","integer":str(value)}]
            ops.extend({"id":i,"type":"int","op":"Call","target":"identity","args":[i-1]} for i in range(1,depth+1))
            expected_main = {"name":"main","ret":"int","entry":"b0","params":[],"blocks":[{"id":"b0","params":[],"ops":ops,"term":{"op":"return","value":depth}}]}
            need({f["name"]:f for f in doc["functions"]} == {"identity":expected_identity,"main":expected_main}, doc)
            need(r.stdout == run(source, unit).stdout, "nondeterministic receipt")
            cases += 1
    # Repeated formal reads and swapped arguments must preserve identity
    # and lexical operand order, not collapse by value or source spelling.
    extra = 0
    for first, second in ((3, 8), (8, 3), (42, 42), (0, 9223372036854775807)):
        source = (
            "fnc pick(int a, int b): int { return a; }\n"
            "fnc relay(int x, int y): int { return pick(y, pick(x, x)); }\n"
            f"fnc main(): int {{ return relay({first}, {second}); }}\n"
        )
        r = run(source, "src/ordered.atto")
        need(r.returncode == 0 and not r.stderr, r.stderr)
        doc = json.loads(r.stdout)
        fs = {f["name"]: f for f in doc["functions"]}
        need(set(fs) == {"pick", "relay", "main"}, doc)
        pick = fs["pick"]["blocks"][0]
        relay = fs["relay"]["blocks"][0]
        main = fs["main"]["blocks"][0]
        need(pick["term"] == {"op":"return","value":0}, pick)
        need(relay["ops"] == [
            {"id":0,"type":"int","op":"Argument","integer":"0"},
            {"id":1,"type":"int","op":"Argument","integer":"1"},
            {"id":2,"type":"int","op":"Call","target":"pick","args":[0,0]},
            {"id":3,"type":"int","op":"Call","target":"pick","args":[1,2]},
        ] and relay["term"] == {"op":"return","value":3}, relay)
        need(main["ops"] == [
            {"id":0,"type":"int","op":"ConstantI64","integer":str(first)},
            {"id":1,"type":"int","op":"ConstantI64","integer":str(second)},
            {"id":2,"type":"int","op":"Call","target":"relay","args":[0,1]},
        ] and main["term"] == {"op":"return","value":2}, main)
        extra += 1
    need(extra == 4, "incomplete ordered call tests")
    print(f"FORGE_CFG_ORDERED cases={extra}")
    # Exact source corpus from executed four-backend run 46556778833.
    arithmetic = (
        ("add", "a + b", "40, 2", "CheckedAdd", "7a5e699f38ea0d8b0d29636d203ae9390d818063fc590c8ce3adcb4a702b8570"),
        ("subtract", "a - b", "44, 2", "CheckedSubtract", "2a3750957741f172e60a9318691a379850b061d39d92fb5a044350625a662e8f"),
        ("multiply", "a * b", "6, 7", "CheckedMultiply", "daf102366f2bf8241498ee05ccf819c4cb6cda446996df0871321619fddd55d0"),
        ("intermediate", "(a + b) - b", "9223372036854775807, 1", "CheckedAdd", "7f1d18d4959efef754424d1884e81a3483a77938a0d5a37b5ea402e49582a0d9"),
    )
    for name, expr, args, opcode, digest in arithmetic:
        source = f"fnc calculate(int a, int b): int {{ return {expr}; }}\npub fnc main(): int {{ return calculate({args}); }}\n"
        need(hashlib.sha256(source.encode()).hexdigest() == digest, name)
        unit = f"src/{name}.atto"
        r = run(source, unit)
        need(r.returncode == 0 and not r.stderr, r.stderr)
        doc = json.loads(r.stdout)
        need(doc["source_sha256"] == digest and doc["unit"] == unit, doc)
        fn = next(f for f in doc["functions"] if f["name"] == "calculate")
        ops = [
            {"id":0,"type":"int","op":"Argument","integer":"0"},
            {"id":1,"type":"int","op":"Argument","integer":"1"},
            {"id":2,"type":"int","op":opcode,"left":0,"right":1},
        ]
        if name == "intermediate":
            ops.append({"id":3,"type":"int","op":"CheckedSubtract","left":2,"right":1})
        need(fn["blocks"] == [{"id":"b0","params":[],"ops":ops,"term":{"op":"return","value":len(ops)-1}}], fn)
        need(r.stdout == run(source, unit).stdout, name)
    print("FORGE_CFG_ARITHMETIC fixtures=4")
    # Dynamic division must keep ordered operands and both runtime checks;
    # faulting inputs are valid source, not a reason to omit evidence.
    division_cases = (
        ("positive", "84, 2"), ("negative", "0 - 7, 3"),
        ("negative_divisor", "7, 0 - 3"), ("zero", "42, 0"),
        ("overflow", "0 - 9223372036854775807 - 1, 0 - 1"),
    )
    for label, args in division_cases:
        source = ("fnc calculate(int a, int b): int { return Integer.div_trunc(a, b); }\n"
                  f"pub fnc main(): int {{ return calculate({args}); }}\n")
        unit = "src/division_" + label + ".atto"
        r = run(source, unit)
        need(r.returncode == 0 and not r.stderr, r.stderr)
        doc = json.loads(r.stdout)
        need(doc["source_sha256"] == hashlib.sha256(source.encode()).hexdigest(), doc)
        fn = next(f for f in doc["functions"] if f["name"] == "calculate")
        need(fn["blocks"] == [{"id":"b0","params":[],"ops":[
            {"id":0,"type":"int","op":"Argument","integer":"0"},
            {"id":1,"type":"int","op":"Argument","integer":"1"},
            {"id":2,"type":"int","op":"CheckedDivide","left":0,"right":1},
        ],"term":{"op":"return","value":2}}], fn)
        need(r.stdout == run(source, unit).stdout, label)
    print("FORGE_CFG_DIVISION fixtures=5")
    negatives = 0
    for source, unit in [
        ("fnc main(): int { return missing; }","main.atto"),
        ("fnc f():int{return 1;} fnc main():int{return true ? f() : 2;}","main.atto"),
        ("fnc main(): int { return true; }","main.atto"),
        ("fnc main(): int { return 42; }","../main.atto"),
        ("fnc main(): int { return 42; }","src//main.atto"),
        ("fnc main(): int { return 42; }","src/../main.atto"),
    ]:
        r = run(source, unit)
        need(r.returncode != 0 and not r.stdout, (source,unit,r.stdout))
        negatives += 1
    need((cases, negatives) == (24,6),"incomplete inventory")
    print(f"FORGE_CFG_CALL cases={cases} negatives={negatives}")

    for unit in ('logical','main.ores','src/日本😀','x'*4096,'src/e\u0301'):
        src='fnc main(): int { return 42; }'
        r=run(src,unit)
        need(r.returncode==0 and json.loads(r.stdout)['unit']==unit,r.stderr)
    print('FORGE_CFG_LOGICAL_UNIT cases=5')

    # Interpose index requests between two native assembly builds from the
    # identical physical source. Compare full bytes, not just result text.
    src = "fnc calculate(int a,int b): int { return a-b; }\nfnc main(): int { return calculate(50,8); }\n"
    path.write_bytes(src.encode("utf-8"))
    def asm():
        p = subprocess.run([sys.argv[1], "emit-call-asm", "x86_64", str(path)],capture_output=True,timeout=30)
        need(p.returncode == 0 and p.stdout and not p.stderr, p.stderr)
        return p.stdout
    baseline=asm()
    for unit in ("logical", "src/日本😀", "src/e\u0301"):
        cfg=run(src,unit)
        facts=subprocess.run([sys.argv[1],"--index-facts-v1",str(path),unit],capture_output=True,timeout=30)
        need(cfg.returncode==facts.returncode==0,(cfg.stderr,facts.stderr))
        a,b=json.loads(cfg.stdout),json.loads(facts.stdout.splitlines()[0])
        need(a["unit"]==b["unit"]==unit,"identity mismatch")
        need(a["source_sha256"]==b["source_sha256"]==hashlib.sha256(src.encode()).hexdigest(),"source mismatch")
        need(baseline==asm(),"ordinary assembly changed")
    for bad in ("fnc main(): bool { return true; }",
                "fnc flag(bool x):bool{return x;} fnc main():int{return 0;}"):
        rejected=run(bad,"logical")
        need(rejected.returncode!=0 and not rejected.stdout,"unsupported signature published")
    print("FORGE_CFG_INVARIANCE assembly_pairs=3 signature_denials=2")

    for flag in ("true","false"):
        src=("fnc pick(bool enabled,int a,int b): int { return if enabled then a else b fi; }\n"
             "fnc main(): int { return pick("+flag+",42,7); }\n")
        unit="src/branch.atto"
        r=run(src,unit)
        need(r.returncode==0 and not r.stderr,r.stderr)
        doc=json.loads(r.stdout)
        fs={f["name"]:f for f in doc["functions"]}
        pick,main=fs["pick"],fs["main"]
        need(pick["params"]==["bool","int","int"],pick)
        need(pick["blocks"][0]["ops"][0]=={"id":0,"type":"bool","op":"Argument","integer":"0"},pick)
        need(pick["blocks"][0]["term"]["op"]=="branch",pick)
        need(any(b["params"] for b in pick["blocks"]),pick)
        need(main["blocks"][0]["ops"][0]=={"id":0,"type":"bool","op":"ConstantBool","boolean":flag=="true"},main)
        need(main["blocks"][0]["ops"][-1]["op"]=="Call",main)
        need(r.stdout==run(src,unit).stdout,"nondeterministic branch receipt")
        facts=subprocess.run([sys.argv[1],"--index-facts-v1",str(path),unit],capture_output=True,timeout=30)
        need(facts.returncode!=0 and not facts.stdout,"declaration profile unintentionally widened")
    for src in [
        "fnc pick(bool enabled,int a,int b):int{return if enabled then a else b fi;} fnc main():int{return pick(1,42,7);}",
        "fnc main():int{return if 1 then 42 else 7 fi;}",
        "fnc main():int{return if true then 42 else false fi;}",
        "fnc main():int{return if true then 42 else missing fi;}",
    ]:
        r=run(src,"src/invalid.atto")
        need(r.returncode!=0 and not r.stdout,"invalid conditional admitted")
    print("FORGE_TYPED_BRANCH_CFG_PASS cases=2 negatives=4")
    for flag in ("true","false"):
        src=("fnc pick(bool enabled,int a,int b): int { let int x = a; if enabled then set x <- b; fi return x; }\n"
             "fnc main(): int { return pick("+flag+",42,7); }\n")
        r=run(src,"src/typed_versions.atto")
        need(r.returncode==0 and not r.stderr,r.stderr)
        doc=json.loads(r.stdout)
        pick=next(f for f in doc["functions"] if f["name"]=="pick")
        need(pick["params"]==["bool","int","int"],pick)
        need(any(b["params"] for b in pick["blocks"]),pick)
        need(r.stdout==run(src,"src/typed_versions.atto").stdout,"nondeterministic combined receipt")
        facts=subprocess.run([sys.argv[1],"--index-facts-v1",str(path),"src/typed_versions.atto"],capture_output=True,timeout=30)
        need(facts.returncode!=0 and not facts.stdout,"named facts expanded")
    print("FORGE_TYPED_BINDING_COMPOSITION_PASS cases=2")
