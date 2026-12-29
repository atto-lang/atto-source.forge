"""Linux x86-64 Forge direct class regression. Run with python3 verification/direct_class_dispatch.py."""
from pathlib import Path
import platform
import re
import random
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
BRIDGE = r'''
#include "compiler/call_native.hpp"
#include <iostream>
#include <iterator>
int main() {
    try {
        std::string source{std::istreambuf_iterator<char>(std::cin), {}};
        auto module = oresforge::calls::parse(source);
        oresforge::calls::verify(module);
        std::cerr << oresforge::calls::interpret(module, {}) << "\n";
        for (const auto& node : module.functions.at(module.entry).nodes) {
            if (node.kind == oresforge::calls::Kind::Call)
                std::cerr << module.functions.at(node.callee).name << "\n";
        }
        std::cout << oresforge::calls::emit_asm(module, oresforge::Arch::X86_64);
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 2;
    }
}
'''
# atto-platform-conformance c3dcc73ee55632fb37c86454f9002764fbcecb69
# Keep source bytes intact for comparison with a separate conformance checkout.
CASES = {
    "reject-wrong-arity": "define class Counter as\n  let int value=40;\n  pub read():int{return self.value;}\nend\npub fnc main():int{\n  let Counter c=new Counter();\n  return c.read(1);\n}\n",
    "reject-duplicate-slot": "define class Counter as\n  let int value=42;\n  pub read():int{return self.value;}\n  pub read():int{return 0;}\nend\npub fnc main():int{return 0;}\n",
    "direct-overload": "define class ValueCell as\n  let int value=20;\n  pub read():int{return self.value;}\n  pub read(int n):int{return self.value+n;}\nend\npub fnc main():int{\n  let ValueCell b=new ValueCell();\n  return b.read()+b.read(2);\n}\n",
    "reject-private-access": "define class ValueCell as\n  let int value=42;\n  hidden():int{return self.value;}\nend\npub fnc main():int{\n  let ValueCell b=new ValueCell();\n  return b.hidden();\n}\n",
    "reject-missing-method": "define class Counter as\n  let int value=40;\n  pub read():int{return self.value;}\nend\npub fnc main():int{\n  let Counter c=new Counter();\n  return c.lookup();\n}\n",
    "direct-counter": "define class Counter as\n  let int value=40;\n  pub read():int{return self.value;}\n  pub add(mut self)(int n):void{self.value=self.value+n;return;}\nend\npub fnc main():int{\n  let mut Counter c=new Counter();\n  c.add(2);\n  return c.read();\n}\n"
}
def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def check(work):
    (work / "bridge.cpp").write_text(BRIDGE)
    (work / "entry.cpp").write_text(
        '#include <cstdint>\n#include <iostream>\nextern "C" std::int64_t oresforge_entry();\n'
        'int main(){std::cout << oresforge_entry() << "\\n";}\n')
    subprocess.run(["g++", "-std=c++20", "-O1", "-I", ROOT,
                    ROOT / "compiler/call_native.cpp", "bridge.cpp", "-o", "bridge"],
                   cwd=work, check=True, timeout=180)

    def compile_guest(source):
        return subprocess.run(["./bridge"], cwd=work, text=True, timeout=10,
                              capture_output=True, input=source)

    # Deterministic differential check against separate Python field arrays.
    rng = random.Random(1339)
    for case in range(150):
        count, instances = rng.randint(1, 7), rng.randint(1, 4)
        initial = [rng.randint(-50, 50) for _ in range(count)]
        state = [initial.copy() for _ in range(instances)]
        dst, src, read = [rng.randrange(count) for _ in range(3)]
        program = ["define class Cell as"]
        program.extend(f"let int f{i}={v};" for i, v in enumerate(initial))
        program.extend([
            f"pub change(mut self)(int a):void{{self.f{dst}=self.f{src}+a;return;}}",
            f"pub get():int{{return self.f{read};}}",
            "end pub fnc main():int{",
        ])
        program.extend(f"let mut Cell c{i}=new Cell();" for i in range(instances))
        for _ in range(rng.randint(1, 8)):
            obj, delta = rng.randrange(instances), rng.randint(-99, 99)
            state[obj][dst] = state[obj][src] + delta
            program.append(f"c{obj}.change({delta});")
        obj = rng.randrange(instances)
        program.append(f"return c{obj}.get();}}")
        result = compile_guest(" ".join(program))
        require(result.returncode == 0 and result.stderr.splitlines()[:1] ==
                [str(state[obj][read])] and result.stdout,
                f"random case {case}: {program!r} {result.stderr!r}")
    print("150 seeded interpreter comparisons passed")

    counter = CASES["direct-counter"]
    overload = CASES["direct-overload"]
    reverse = overload.replace("  pub read():int{return self.value;}\n", "").replace(
        "\nend", "\n  pub read():int{return self.value;}\nend")
    pair = """define class Pair as
  let int z=10;
  let int a=2;
  pub bump(mut self)(int n):void{self.a=self.a+self.z+n;return;}
  pub sum():int{return self.z+self.a;}
end
pub fnc main():int{
  let mut Pair x=new Pair();
  let mut Pair y=new Pair();
  x.bump(1);
  y.bump(5);
  x.bump(2);
  return x.sum()+y.sum();
}
"""
    # x=(10,25), y=(10,17). Swap declaration order without changing meaning.
    reordered = pair.replace("let int z=10;\n  let int a=2;", "let int a=2; let int z=10;")
    wide = pair.replace("let int z=10;", "let int z=10; let int u=1; let int v=2; let int w=3;")
    mixed = pair.replace("let mut Pair y", "let Pair y").replace("y.bump(5);", "")
    # Keep source arity at one while filling every internal argument slot.
    full = wide.replace("let int w=3;", "let int w=3; let int d=4; let int e=5;")
    four = pair.replace("x.bump(1);", "let Pair u=new Pair(); let Pair v=new Pair(); x.bump(1);")
    for source, expected, slots in [
        (full, 62, [0, 0, 0, 1, 1]),
        (four.replace("x.sum()+y.sum()", "u.sum()+v.sum()"), 24, [0, 0, 0, 1, 1]),
        (pair.replace("return self.z+self.a;", "return self.z;"), 20, [0, 0, 0, 1, 1]),
        (pair.replace("return self.z+self.a;", "return self.a;"), 42, [0, 0, 0, 1, 1]),
        (pair, 62, [0, 0, 0, 1, 1]),
        (reordered, 62, [0, 0, 0, 1, 1]),
        (wide, 62, [0, 0, 0, 1, 1]),
        (mixed, 47, [0, 0, 1, 1]),
        (pair.replace("x.sum()+y.sum()", "x.sum()"), 35, [0, 0, 0, 1]),
        (pair.replace("x.sum()+y.sum()", "y.sum()"), 27, [0, 0, 0, 1]),
        (reverse, 42, [1, 0]),
        (counter, 42, [1, 0]),
        (overload, 42, [0, 1]),
        (counter.replace("c.add(2);", "c.add(7); c.add(-4);"), 43, [1, 1, 0]),
        (overload.replace("read", "inspect").replace("b.inspect(2)", "b.inspect(9)"),
         49, [0, 1]),
    ]:
        result = compile_guest(source)
        targets = ["Counter.add"] * (len(slots)-1) + ["Counter.read"]
        if "class Pair" in source:
            targets = ["Pair.bump" if slot == 0 else "Pair.sum" for slot in slots]
        if "class ValueCell" in source:
            name = "inspect" if "inspect" in source else "read"
            targets = [f"ValueCell.{name}$arity{i}" for i in (0, 1)]
        require(result.returncode == 0 and result.stderr.splitlines() == [str(expected), *targets],
                result.stderr)
        calls = re.findall(r"^\s*callq?\s+\.Lores_fn_([01])\s*$", result.stdout, re.M)
        require(list(map(int, calls)) == slots, f"unexpected call order {calls}")
        require(not re.search(r"^\s*(?:call|jmp)q?\s+\*", result.stdout, re.M),
                "unexpected indirect transfer")
        (work / "guest.s").write_text(result.stdout)
        for opt in ["-O0", "-O2"]:
            subprocess.run(["g++", opt, "entry.cpp", "guest.s", "-o", "guest"],
                           cwd=work, check=True, timeout=30)
            value = subprocess.check_output(["./guest"], cwd=work, text=True, timeout=5)
            require(value == f"{expected}\n", f"host {opt}: {value!r}")
            print(slots, opt, value.strip())

    require(reordered != pair, "field order control did not change source")
    for source, diagnostic in [
        (full.replace("let int z", "let int extra=0; let int z"), "method parameter budget exceeded"),
        (pair.replace("let int a", "let int z"), "duplicate field"),
        (pair.replace("Pair y=", "Pair x="), "duplicate receiver"),
        (pair.replace("y.bump", "other.bump"), "unknown receiver"),
        (pair.replace("let mut Pair y", "let Pair y"), "immutable receiver"),
        (pair.replace("self.z+n", "self.unknown+n"), "unknown field"),
        (pair.replace("bump(5)", "bump()"), "wrong-arity"),
        (pair.replace("pub sum()", "pub z()"), "field-method collision"),
        (pair.replace("let int a=2;", "".join(f"let int f{i}=0;" for i in range(8))), "class field budget exceeded"),
        (pair.replace("x.bump(1);", "".join(f"let Pair obj{i}=new Pair();" for i in range(3))), "class receiver budget exceeded"),
        (CASES["reject-private-access"], "private-access"),
        (CASES["reject-wrong-arity"], "wrong-arity"),
        (CASES["reject-missing-method"], "unknown-method"),
        (CASES["reject-duplicate-slot"], "duplicate-slot"),
        (counter.replace("self.value=self.value+n", "self.value=self.other+n"), "unknown field"),
        (counter.replace("int n", "int n,int n"), "duplicate parameter"),
        (counter.replace("c.add(2);", "c.add(true);"), "matcher requires signed i64 literal"),
        (counter.replace("let mut", "let"), "immutable receiver"),
        (counter.replace("c.add(2);", "c.read();"), "unsupported method result context"),
        (counter.replace("Counter", "Box"), "reserved class profile identifier"),
        (counter.replace("c.add(2);", "c.add(1);" * 33), "class update budget exceeded"),
        (counter + "fnc extra():int{return 0;}", "trailing class source"),
        (overload.replace("new ValueCell", "new Other"), "unexpected token"),
        (overload.replace(" as", " extends Base as"), "unexpected token"),
    ]:
        result = compile_guest(source)
        require(result.returncode == 2 and not result.stdout and
                result.stderr.startswith(diagnostic + " at byte "), result.stderr)
        print(result.stderr.strip())


if __name__ == "__main__":
    require((platform.system(), platform.machine()) == ("Linux", "x86_64"),
            "requires Linux x86-64")
    with tempfile.TemporaryDirectory() as tmp:
        check(Path(tmp))
