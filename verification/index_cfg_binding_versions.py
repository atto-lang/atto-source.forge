"""Normal-flow SSA projection checked against actual compiled native outcomes."""
import hashlib
import json
import pathlib
import subprocess
import sys
import tempfile

compiler, cxx = sys.argv[1:]
lo, hi = -(1 << 63), (1 << 63) - 1

def need(ok, why):
    if not ok:
        raise AssertionError(why)

def execute_cfg(doc):
    fn, = doc["functions"]
    blocks = {b["id"]: b for b in fn["blocks"]}
    need(len(blocks) == len(fn["blocks"]), "duplicate block")
    ids = [x["id"] for b in blocks.values() for x in b["params"] + b["ops"]]
    need(len(ids) == len(set(ids)), "duplicate SSA definition")
    # Static normal-flow dominance: the intersection of predecessor environments
    # must contain every use; each edge supplies exactly the target's parameters.
    pred = {k: [] for k in blocks}
    for k,b in blocks.items():
        t = b["term"]
        edges = [t["edge"]] if t["op"] == "jump" else [t["yes"],t["no"]] if t["op"] == "branch" else []
        for e in edges:
            need(e["target"] in blocks, "invalid target")
            need(len(e["args"]) == len(blocks[e["target"]]["params"]), "edge arity")
            pred[e["target"]].append((k,e))
    avail = {}
    while len(avail) < len(blocks):
        before = len(avail)
        for k,b in blocks.items():
            if k in avail or any(p not in avail for p,_ in pred[k]):
                continue
            need(k == fn["entry"] or pred[k], "unreachable block")
            live = set.intersection(*(avail[p] for p,_ in pred[k])) if pred[k] else set()
            for p,e in pred[k]:
                need(set(e["args"]) <= avail[p], "undominated edge argument")
            live.update(x["id"] for x in b["params"])
            for op in b["ops"]:
                need(all(op[x] in live for x in ("left","right") if x in op), "undominated operand")
                live.add(op["id"])
            t = b["term"]
            need(all(t[x] in live for x in ("value","condition") if x in t), "undominated terminator")
            avail[k] = live
        need(len(avail) > before, "cyclic CFG")
    values, incoming, bid = {}, [], fn["entry"]
    for _ in range(len(blocks)):
        b = blocks[bid]
        for p,v in zip(b["params"],incoming):
            values[p["id"]] = v
        for op in b["ops"]:
            name = op["op"]
            if name == "ConstantI64":
                v = int(op["integer"])
            elif name == "ConstantBool":
                v = op["boolean"]
            else:
                a = values[op["left"]]
                if name == "BoolNot":
                    v = not a
                else:
                    z = values[op["right"]]
                    if name == "CheckedAdd":
                        v = a+z
                    elif name == "CheckedSubtract":
                        v = a-z
                    elif name == "CheckedDivide":
                        if z == 0: return (0,0,65538)
                        if a == lo and z == -1: return (0,0,65537)
                        v = (abs(a)//abs(z)) * (-1 if (a<0)!=(z<0) else 1)
                    elif name == "EqualI64":
                        v = a == z
                    else:
                        raise AssertionError(name)
                    if type(v) is int and not lo <= v <= hi:
                        return (0,0,65537)
            values[op["id"]] = v
        t = b["term"]
        if t["op"] == "return":
            return (values[t["value"]],0,0)
        e = t["edge"] if t["op"] == "jump" else t["yes"] if values[t["condition"]] else t["no"]
        incoming = [values[x] for x in e["args"]]
        bid = e["target"]
    raise AssertionError("CFG execution budget")

with tempfile.TemporaryDirectory() as temp:
    root = pathlib.Path(temp)
    src, asm, driver, exe = [root/x for x in ("main.atto","main.s","driver.cpp","guest")]
    driver.write_text("""#include <cstdint>
#include <iostream>
struct Outcome {std::int64_t value; std::uint64_t tag,effect;};
extern "C" void oresforge_entry_effect(Outcome*);
int main(){Outcome o{};oresforge_entry_effect(&o);std::cout<<o.value<<' '<<o.tag<<' '<<o.effect<<'\\n';}
""")
    def run(args):
        return subprocess.run(args,capture_output=True,timeout=30)
    def check(source, expected, joins):
        src.write_text(source)
        native = [compiler,"emit-call-asm","x86_64",str(src)]
        first = run(native)
        need(first.returncode == 0 and first.stdout and not first.stderr, first.stderr)
        cfg = [compiler,"--index-cfg-v1",str(src),"src/versions.atto"]
        receipt = run(cfg)
        need(receipt.returncode == 0 and not receipt.stderr, receipt.stderr)
        doc = json.loads(receipt.stdout)
        need(doc["source_sha256"] == hashlib.sha256(source.encode()).hexdigest(),"digest")
        need(sum(len(b["params"]) for f in doc["functions"] for b in f["blocks"]) == joins,"join count")
        need(execute_cfg(doc) == expected, (source,expected,doc))
        need(run(cfg).stdout == receipt.stdout,"nondeterministic CFG")
        need(run(native).stdout == first.stdout,"index changed native code")
        asm.write_bytes(first.stdout)
        built = run([cxx,"-std=c++20","-O2","-Wall","-Wextra","-Werror",str(driver),str(asm),"-o",str(exe)])
        need(built.returncode == 0,built.stderr)
        result = run([str(exe)])
        need(result.returncode == 0 and not result.stderr and tuple(map(int,result.stdout.split())) == expected,(source,result))
    cases = 0
    for start in (0,7,41,hi-2):
        for a in (False,True):
            for b in (False,True):
                source = f"pub fnc main(): int {{ let int x = {start}; if {str(a).lower()} then set x <- x + 1; fi if {str(b).lower()} then set x <- x + 1; fi return x; }}\n"
                check(source,(start+int(a)+int(b),0,0),2)
                rejected = run([compiler,"--index-facts-v1",str(src),"src/versions.atto"])
                need(rejected.returncode != 0 and not rejected.stdout,"mutable names exported")
                cases += 1
    for body,expect,joins in (
        ("let int x = 42; if false then set x <- Integer.div_trunc(1, 0); fi return x;",(42,0,0),1),
        ("let int x = 42; if true then set x <- Integer.div_trunc(1, 0); fi return x;",(0,0,65538),1),
        ("let int x = 9223372036854775807; if true then set x <- x+1; fi return x;",(0,0,65537),1),
        ("let int x = Integer.div_trunc(1, 0); if true then set x <- 42; fi return x;",(0,0,65538),1),
        ("const int x = 40; const int y = x+2; return y;",(42,0,0),0),
        ("let int x = 40; const int old = x; if true then set x <- x+2; fi return x-old;",(2,0,0),1),
    ):
        check("pub fnc main(): int {"+body+"}\n",expect,joins)
        cases += 1
    for bad in (
        "pub fnc main():int{const x=1; if true then set x <- 42; fi return x;}",
        "pub fnc main():int{let int x=1; if true then set x <- false; fi return x;}",
        "pub fnc main():int{let int x=1; if true then set missing <- 42; fi return x;}",
        "pub fnc main():int{let int x=1; x=42; return x;}",
    ):
        src.write_text(bad)
        result=run([compiler,"--index-cfg-v1",str(src),"src/versions.atto"])
        need(result.returncode!=0 and not result.stdout,"invalid CFG published")
    need(cases==22,"case inventory")
    print(f"FORGE_CFG_BINDING_VERSIONS_PASS cases={cases} negative=4 named_denials=16")
