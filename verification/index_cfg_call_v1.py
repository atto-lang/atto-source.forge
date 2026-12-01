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
    negatives = 0
    for source, unit in [
        ("fnc main(): int { return missing; }","main.atto"),
        ("fnc main(): int { return 1 + 2; }","main.atto"),
        ("fnc main(): int { return true; }","main.atto"),
        ("fnc main(): int { return 42; }","../main.atto"),
        ("fnc main(): int { return 42; }","main.ores"),
        ("fnc main(): int { return 42; }","x"*1020+".atto"),
    ]:
        r = run(source, unit)
        need(r.returncode != 0 and not r.stdout, (source,unit,r.stdout))
        negatives += 1
    need((cases, negatives) == (24,6),"incomplete inventory")
    print(f"FORGE_CFG_CALL cases={cases} negatives={negatives}")
