#!/usr/bin/env python3
"""Exercise the scalar parser, evaluator and emitted C++ guests together."""
import json
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

root = Path(__file__).resolve().parents[1]
fixture = json.loads((root / "tests/fixtures/pure-conditionals-scalar-v1.json").read_text())
cc = [os.environ.get("CXX", "c++"), "-std=c++20", "-I", str(root / "include")]
cases = []
for case in fixture["cases"]:
    # Forge's closed scalar entry point takes no arguments.
    assert case["source"].startswith("pub fnc main(int x): int {")
    for x, expected in zip(fixture["inputs"], case["expected"], strict=True):
        source = case["source"].replace("main(int x): int {", f"main(): int {{ const int x = {x};", 1)
        cases.append((source, str(expected)))
assert len(cases) == 396
for body, result in [
    ("if false do return 0; elif true do return 42; else do return Integer.div_trunc(1,0); fi", 42),
    ("if false do elif false do else return 42; fi return Integer.div_trunc(1,0);", 42),
    ("if true do else do return Integer.div_trunc(1,0); fi return 42;", 42),
    ("return if true then 1; 42; else Integer.div_trunc(1,0) fi;", 42),
    ("return if false then Integer.div_trunc(1,0) elif true then 2, 42 else 3 fi;", 42),
    ("return if true then const int a = 9223372036854775807 + 1; 42 else 0 fi;", "checked_overflow"),
]:
    cases.append(("pub fnc main(): int { "+body+" }", str(result)))
for expr in [
    "if 3 then 4 elif 4 then 5 else 8 fi",
    "if true then 42 else 0 elif true then 3 fi",
    "if true then 42 else const int a = 1; fi",
    "if true then const int a = 1; a else a fi",
    "if true then 42 else 1, fi",
    "if true then 42 else return 0 fi",
    "if true then 42 else let int a = 1; a fi",
    "if true then 42 else stdio.out.write(1); 0 fi",
    "if true then 42 elif await work() then 0 else 1 fi",
    "if true then 42 else task<int> { return 3; } fi",
    "if true then 42 else spawn Worker() fi",
    "if true then 42 else actor.send(1) fi",
    "if true then 42 else do 3 fi",
    "if true then 42 else missing() fi",
    "if true then 42 else x = 3; x fi",
    "if true then 1 " + "elif false then 2 " * 127 + "else 3 fi",
]:
    cases.append(("pub fnc main():int {return "+expr+";}", "reject"))
cases.append(("fnc loud():int{stdio.out.write(1);return 0;} fnc relay():int{return loud();} "
              "pub fnc main():int{return if true then 42 else relay() fi;}", "reject"))

with TemporaryDirectory() as tmp:
    work = Path(tmp)
    subprocess.run(cc + [str(root / "tests/pure_conditionals_driver.cpp"), "-o", "driver"],
                   cwd=work, check=True)
    native = []
    for index, (source, expected) in enumerate(cases):
        result = subprocess.run(["./driver"], input=source, text=True, cwd=work,
                                capture_output=True, timeout=10)
        assert result.returncode == 0 and result.stdout.strip() == expected, (index,source,expected,result)
        if expected != "reject":
            native.append((index,expected))
            (work / "guest.cpp").rename(work / f"g{index}.cpp")
    for start in range(0,len(native),24):
        chunk = native[start:start+24]
        unit = "".join(f'#define main guest{i}\n#include "g{i}.cpp"\n#undef main\n' for i,_ in chunk)
        unit += "int main(int argc,char** argv){switch(std::atoi(argv[1])){"
        unit += "".join(f"case {i}:return guest{i}();" for i,_ in chunk)
        (work / "all.cpp").write_text(unit+"}return 99;}\n")
        for opt in ["-O0", "-O2"]:
            subprocess.run(cc + [opt, "all.cpp", "-o", "guest"], cwd=work, check=True)
            for i,expected in chunk:
                r = subprocess.run(["./guest",str(i)],cwd=work,capture_output=True,text=True,timeout=5)
                want = (70,"","E_OVERFLOW\n") if expected=="checked_overflow" else (0,expected+"\n","")
                assert (r.returncode,r.stdout,r.stderr)==want, (i,opt,r,want)
    print(f"{len(native)*2} native executions, {len(cases)-len(native)} rejections passed")
