import hashlib,json,pathlib,sys,tempfile
from native_call_executable import build,execute,require
compiler,cc=sys.argv[1:]
with tempfile.TemporaryDirectory() as d:
    root=pathlib.Path(d)
    count=0
    for a in (False,True):
        for b in (False,True):
            for x,y in ((42,7),(7,42),(0,9)):
                source=f"fnc main():int{{return {str(a).lower()} ? ({str(b).lower()} ? {x} : {y}) : 17;}}\n"
                src,exe,asm=build(compiler,cc,root,"nested",source,0)
                r=execute([compiler,"--index-cfg-v1",str(src),"logical"],root)
                require(r.returncode==0,r.stderr)
                f=json.loads(r.stdout)["functions"][0]
                blocks={b["id"]:b for b in f["blocks"]};values={};incoming=[];bid=f["entry"]
                for _ in range(20):
                    block=blocks[bid]
                    for p,v in zip(block["params"],incoming):values[p["id"]]=v
                    for op in block["ops"]:
                        require(op["id"] not in values,"duplicate def")
                        values[op["id"]]=op["boolean"] if op["op"]=="ConstantBool" else int(op["integer"])
                    t=block["term"]
                    if t["op"]=="return":break
                    e=t["edge"] if t["op"]=="jump" else t["yes"] if values[t["condition"]] else t["no"]
                    incoming=[values[x] for x in e["args"]];bid=e["target"]
                else:raise AssertionError("fuel")
                want=(x if b else y) if a else 17
                require(values[t["value"]]==want,"receipt result")
                g=execute([str(exe)],root)
                require((g.returncode,g.stdout,g.stderr)==(0,(str(want)+"\n").encode(),b""),"native result")
                require(r.stdout==execute([compiler,"--index-cfg-v1",str(src),"logical"],root).stdout,"receipt replay")
                count+=1
    require(count==12,"inventory")
    source="fnc main():int{return true ? 42 : Integer.div_trunc(42,0);}\n"
    src,exe,asm=build(compiler,cc,root,"lazy",source,0)
    r=execute([compiler,"--index-cfg-v1",str(src),"logical"],root)
    require(r.returncode==0,r.stderr)
    f=json.loads(r.stdout)["functions"][0]
    require(any(o["op"]=="CheckedDivide" for b in f["blocks"] for o in b["ops"]),"missing division")
    require(not any(o["op"]=="CheckedDivide" for o in f["blocks"][0]["ops"]),"eager division")
    require(execute([str(exe)],root).stdout==b"42\n","lazy native result")
    print("FORGE_CONDITIONAL_CFG_PASS cases=12 lazy=1 native_calls=13")
