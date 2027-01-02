#!/usr/bin/env python3
"""Run unmodified Chapter 27 sources through the x86-64 callable ABI."""
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

fixture = json.loads((Path(__file__).parent / "fixtures/pure-conditionals-scalar-v1.json").read_text())
compiler = Path(sys.argv[1]).resolve()
driver = r"""
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <inttypes.h>
struct outcome { int64_t value; uint64_t tag,effect; };
extern void oresforge_entry_effect(struct outcome*, int64_t);
int main(int argc, char **argv) {
  for(int i=1; i<argc; ++i) {
    struct outcome out={0,99,99};
    oresforge_entry_effect(&out, strtoll(argv[i],0,10));
    if(out.effect==65537) puts("checked_overflow");
    else if(out.effect || out.tag) return 1;
    else printf("%" PRId64 "\n",out.value);
  }
  return 0;
}
"""
with TemporaryDirectory() as tmp:
    work = Path(tmp)
    (work / "driver.c").write_text(driver)
    def compile_guest(source):
        (work / "guest.atto").write_text(source)
        return subprocess.run([compiler,"emit-call-asm","x86_64","guest.atto"],
                              cwd=work,capture_output=True,text=True,timeout=15)

    def run(source, inputs, expected):
        result = compile_guest(source)
        assert result.returncode == 0 and result.stdout, (source,result.stderr)
        (work / "guest.s").write_text(result.stdout)
        subprocess.run(["cc","-O2","driver.c","guest.s","-o","guest"],cwd=work,check=True)
        guest = subprocess.run(["./guest",*map(str,inputs)],cwd=work,check=True,
                               capture_output=True,text=True,timeout=10)
        assert guest.stdout.splitlines()==list(map(str,expected)), (source,guest.stdout,expected)

    for case in fixture["cases"]:
        run(case["source"],fixture["inputs"],case["expected"])
    assert len(fixture["cases"])*len(fixture["inputs"])==396
    for marker in ["","do"]:
        run("pub fnc main(int x):int{if x < 0 do return 1; elif x eq 0 do return 2; else "
            +marker+" return 3; fi}",[-1,0,1],[1,2,3])
    run("fnc twice(int x):int{return x*2;} pub fnc main(int x):int{"
        "return if x eq 0 then 42 else const int a = twice(x); twice(a) fi;}",[0,2],[42,8])
    run("pub fnc main(int x):int{return if true then x else 0 fi;}",[7],[7])
    helpers = ("fnc change(int x):int{let int y=x;set y <- y+1;return y;}"
               "fnc indirect(int x):int{return change(x);}")
    run(helpers+"pub fnc main(int x):int{if true do return indirect(x); else do return 0; fi}",[2],[3])
    for expr in ["if true then 1 else indirect(x) fi",
                 "if true then 1 elif indirect(x) > 0 then 2 else 0 fi",
                 "if false then change(x); 3 else 1 fi", "true ? 1 : indirect(x)"]:
        result=compile_guest(helpers+"pub fnc main(int x):int{return "+expr+";}")
        assert result.returncode and not result.stdout and "E_IF_EFFECT" in result.stderr, (expr,result)
    for expr in ["if 1 then 2 else 3 fi","if true then 1 elif false then 2 else 3",
                 "if true then const int a = 3; a else a fi","if true then 1 else 2, fi",
                 "if true then 1 else let int y = 1; y fi"]:
        result=compile_guest("pub fnc main(int x):int{return "+expr+";}")
        assert result.returncode and not result.stdout, (expr,result)
    run("pub fnc main(int x):int{if x eq 0 do elif x eq 1 do return 1; else do fi return 7;}",
        [0,1,2],[7,1,7])
    run("pub fnc main(int x):int{if false do return 1; else do if true then return 2; else return 3; fi fi}",
        [0],[2])
    # Independent first-match oracle. Repeated tests distinguish first and last matches.
    inputs=list(range(-64,64))
    for index in range(80):
        head=["if","ifnot","unless"][index%3]
        tests=[(index*3+j*5)%7-3 for j in range(1+index%10)]
        arms=" ".join(f"{head if j==0 else 'elif'} x eq {v} then {index+j}" for j,v in enumerate(tests))
        expected=[next((index+j for j,v in enumerate(tests)
                        if (x==v) != (j==0 and head!='if')), -1) for x in inputs]
        run("pub fnc main(int x):int{return "+arms+" else -1 fi;}",inputs,expected)
    # A successful imperative control prevents syntax rejection from counting as purity.
    for depth in range(1,11):
        defs=helpers
        for j in range(depth):
            prev="change" if j==0 else f"f{j-1}"
            defs+=f"fnc f{j}(int x):int{{return {prev}(x);}}"
        call=f"f{depth-1}(x)"
        run(defs+"pub fnc main(int x):int{return "+call+";}",[4],[5])
        for prefix in range(10):
            value="("*prefix+call+")"*prefix
            for expr in [f"true ? 0 : {value}",f"false ? {value} : 0",
                         f"if true then 0 else {value} fi",f"if false then {value} else 0 fi",
                         f"if {value} > 1 then 0 else 1 fi",
                         f"if true then 0 elif {value} > 1 then 2 else 3 fi",
                         f"if false then const int q = {value}; q else 0 fi",
                         f"if true then 0 else {value}; 1 fi",
                         f"if true then 0 else 2, {value} fi",
                         f"if true then 0 else if false then {value} else 1 fi fi"]:
                r=compile_guest(defs+"pub fnc main(int x):int{return "+expr+";}")
                assert r.returncode and not r.stdout and "E_IF_EFFECT" in r.stderr, (expr,r)
    print("10240 generated outcomes, 1000 resolved mutation rejections and 14 controls passed")
    print("396 unmodified guest outcomes, 10 additional executions, 9 rejections passed")
