"""Linux x86-64 Forge direct class regression. Run with python3 verification/direct_class_dispatch.py."""
from pathlib import Path
from itertools import product
import platform
import hashlib
import json
import re
import random
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
BRIDGE = r'''
#include "compiler/call_native.hpp"
#include <iostream>
#include <iterator>
int main(int argc, char** argv) {
    try {
        std::string source{std::istreambuf_iterator<char>(std::cin), {}};
        auto module = oresforge::calls::parse(source);
        oresforge::calls::verify(module);
        for (int i=1; i<argc; ++i) {
            std::int64_t tag=std::stoll(argv[i]);
            auto result=oresforge::calls::interpret_effect(module,{&tag,1});
            if (result.effect!=oresforge::calls::ArithmeticStatus::Ok)
                std::cerr << "error " << static_cast<std::uint64_t>(result.effect);
            else std::cerr << result.value;
            std::cerr << "\n";
        }
        if (argc==1) {
            std::cerr << oresforge::calls::interpret(module, {}) << "\n";
            for (const auto& node : module.functions.at(module.entry).nodes) {
                if (node.kind == oresforge::calls::Kind::Call)
                    std::cerr << module.functions.at(node.callee).name << "\n";
            }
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
# Shared nominal dispatch cases, also checked against chapter 27.
DEEP = """define interface Reader as
  read(int n):int;
end
define class Base as
  let int seed=3;
  pub read():int{return self.seed;}
  pub read(int n):int{return self.seed+n;}
  pub bump(mut self)(int n):void{self.seed=self.seed+n;return;}
end
define class Mid extends Base implements Reader as
  pub read(int n):int{return n+10;}
  pub extra():int{return 99;}
end
define class Peer extends Base as
  pub extra():int{return 99;}
end
define class Leaf extends Mid as end
define class Tip extends Leaf as
  pub read(int n):int{return n+20;}
end
pub fnc main(int tag):int{
  let Reader x=tag eq 0 ? new Leaf() : new Tip();
  return x.read(7);
}
"""
NOMINAL = [
("interface",DEEP,[17,27]),
("middle",DEEP.replace("let Reader","let mut Mid").replace("return x.read(7);","x.bump(2);return x.read()+x.read(7)+x.extra();"),[121,131]),
("inherited",DEEP.replace("Mid extends Base implements Reader","Mid extends Base").replace("Leaf extends Mid","Leaf extends Mid implements Reader"),[17,27]),
("sibling",DEEP.replace("let Reader","let Mid").replace("new Tip","new Peer"),"incompatible receiver"),
("structural",DEEP.replace("new Tip","new Peer"),"incompatible receiver"),
("hidden",DEEP.replace("x.read(7)","x.extra()"),"unknown-method"),
("arity",DEEP.replace("x.read(7)","x.read()"),"wrong-arity"),
("unused",DEEP.replace("Peer extends Base as","Peer extends Base implements Reader as").replace("pub read(int n):int{return self.seed+n;}",""),"missing interface slot"),
("private",DEEP.replace("pub extra()", "extra()").replace("read(int n):int;","extra():int;"),"incompatible interface slot"),
("mutation",DEEP.replace("read(int n):int;","bump(int n):int;"),"incompatible interface slot"),
("override",DEEP.replace("pub read(int n):int{return n+20;", "read(int n):int{return n+20;"),"invalid override visibility"),
("cycle",DEEP.replace("Leaf extends Mid","Leaf extends Leaf"),"unsupported base class")]

def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def check(work):
    corpus = (json.dumps(NOMINAL, indent=2) + "\n").encode()
    require(hashlib.sha256(corpus).hexdigest() ==
            "4c55cb940bb554b73f045b61c143c2149fdf69f981e45f3238b23c8a862d4972",
            "nominal-dispatch-v1 corpus drift")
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

    dynamic = """define class Base as
  let int seed=3;
  pub read():int{return self.seed;}
  pub read(int n):int{return self.seed+n;}
  pub bump(mut self)(int n):void{self.seed=self.seed+n;return;}
end
define class Left extends Base as
  pub read(int n):int{return n+10;}
  pub extra():int{return 99;}
end
define class Right extends Base as
  pub read(int n):int{return n+20;}
end
pub fnc main(int tag):int{
  let mut Base x=tag eq 0 ? new Left() : new Right();
  x.bump(2);
  return x.read()+x.read(7);
}
"""
    # One binary per source. Repeatedly change receiver on the very same site.
    (work / "runtime.cpp").write_text(r"""
#include <cstdint>
#include <iostream>
struct Result { std::int64_t value; std::uint64_t status; };
extern "C" Result oresforge_entry_checked(std::int64_t);
int main() {
    std::int64_t tag;
    while (std::cin >> tag) {
        auto result = oresforge_entry_checked(tag);
        if (result.status) std::cout << "error " << result.status;
        else std::cout << result.value;
        std::cout << "\n";
    }
}
""")
    # Compile each fixed host harness once, then link each fresh guest.
    for opt in ["-O0", "-O2"]:
        subprocess.run(["g++", opt, "-c", "entry.cpp", "-o", f"entry{opt}.o"],
                       cwd=work, check=True, timeout=120)
    subprocess.run(["g++", "-O2", "-fPIE", "-c", "runtime.cpp", "-o", "runtime.o"],
                   cwd=work, check=True, timeout=120)
    tags = [0, 1, 0, -1, 1 << 32, -(1 << 63), (1 << 63)-1, 0]
    wide = dynamic.replace("let int seed", "".join(
        f"let int f{i}={i};" for i in range(6)) + "let int seed")
    keys = [0, -1, 1 << 32, 1, 23, -42, (1 << 63)-1]
    tags.extend([23, -42, 999, 0, 1 << 32])
    children = "".join(
        f"define class C{i} extends Base as pub read(int n):int{{return n+{i};}} end "
        for i in range(8))
    chain = "".join(f"tag eq {key} ? new C{i}() : " for i, key in enumerate(keys))
    eight = wide.replace("pub fnc main", children + "pub fnc main").replace(
        "tag eq 0 ? new Left() : new Right()", chain + "new C7()")
    triple = dynamic.replace("new Right()", "tag eq -1 ? new Base() : new Right()")
    # The interface has no field offsets. Its inherited writer targets the
    # second field, while read(int) dispatches through the runtime receiver.
    mutable = (DEEP.replace("  read(int n):int;",
                            "  read(int n):int; read():int; bump(mut self)(int n):void;")
               .replace("let int seed", "let int padding=81; let int seed")
               .replace("let Reader x", "let mut Reader x")
               .replace("return x.read(7);", """let mut Reader y=new Leaf();
  x.bump(2); y.bump(5);
  return x.read()+y.read()+x.read(7);"""))
    overflow = mutable.replace("x.bump(2)", "x.bump(9223372036854775807)")
    mutable_rejections = [
        (mutable.replace("let mut Reader x", "let Reader x"), "immutable receiver"),
        (mutable.replace("pub bump", "bump"), "incompatible interface slot"),
        (mutable.replace("bump(mut self)(int n):void;", "read(mut self)(int n):void;"),
         "duplicate-slot"),
        (mutable.replace("bump(mut self)(int n):void;", "extra(mut self)():void;"),
         "incompatible interface slot"),
        (mutable.replace("bump(mut self)(int n):void;", "bump(int n):int;"),
         "incompatible interface slot"),
        (mutable.replace("bump(mut self)(int n):void;", "bump(mut self)():void;"),
         "missing interface slot"),
        (mutable.replace("return x.read()+", "return x.bump(3)+"),
         "unsupported method result context"),
        (mutable.replace("x.bump(2);", "x.read();"), "unsupported method result context"),
        (mutable.replace("bump(mut self)(int n):void;", "bump(mut self)(int n):int;"),
         "unexpected token"),
        (mutable.replace("bump(mut self)(int n):void;", "bump(mut other)(int n):void;"),
         "unexpected token"),
    ]
    mutable_cases = [(mutable, [30, 40]), (overflow, ["error 65537", "error 65537"]),
                     *mutable_rejections]
    encoded = (json.dumps(mutable_cases, indent=2) + "\n").encode()
    require(hashlib.sha256(encoded).hexdigest() ==
            "c3e61913b44a3b2a407b00d2b6803b33d2233fcbee82aa55a457ca5fe279f2a1",
            "mutable-interface-dispatch-v1 corpus drift")
    cases = [
        (mutable, {0: 30}, 40, 1, 2),
        (overflow, {}, "error 65537", 1, 2),
        (eight, {key: 12+i for i, key in enumerate(keys)}, 19, 1, 8),
        (triple, {0: 22, -1: 17}, 32, 1, 3),
        (triple.replace("eq -1", "eq 0"), {0: 22}, 32, 1, 3),
        (triple.replace("new Base()", "new Left()").replace("new Right()", "new Left()"),
         {}, 22, 0, 3),
    ]
    cases.extend((source, {key: yes}, no, count, 2) for source, key, yes, no, count in [
        (dynamic, 0, 22, 32, 1),
        (wide, 0, 22, 32, 1),
        (dynamic.replace("tag eq 0", "tag == -1"), -1, 22, 32, 1),
        (dynamic.replace("new Right()", "new Base()"), 0, 22, 17, 1),
        (dynamic.replace("new Right()", "new Left()"), 0, 22, 22, 0),
        (dynamic.replace("x.read()+", "x.read(1)+"), 0, 28, 48, 2),
        (dynamic.replace("n+20", "n+9223372036854775807"), 0, 22, "error 65537", 1),
    ])
    cases.extend((source, {0: want[0]}, want[1], 1, 2)
                 for _, source, want in NOMINAL if isinstance(want, list))
    for source, outcomes, default, count, width in cases:
        expected = [str(outcomes.get(tag, default)) for tag in tags]
        result = subprocess.run(["./bridge", *map(str, tags)], cwd=work, text=True,
                                input=source, capture_output=True, timeout=10)
        require(result.returncode == 0 and result.stderr.splitlines() == expected, result.stderr)
        require(result.stdout.count("call *%rax") == count and
                len(re.findall(r"^\.Lores_vslot_\d+:$", result.stdout, re.M)) == count,
                "incorrect dynamic site count")
        labels = re.findall(r"\.long (\.Lores_fn_\d+) - \.Lores_vslot_", result.stdout)
        require(len(labels) == width * count and
                all(label + ":\n  endbr64\n" in result.stdout for label in labels),
                "missing indirect branch landing instruction")
        (work / "runtime.s").write_text(result.stdout)
        subprocess.run(["g++", "-O2", "-fPIE", "-pie", "-Wl,-z,text", "runtime.o",
                        "runtime.s", "-o", "runtime"], cwd=work, check=True, timeout=90)
        native = subprocess.run(["./runtime"], cwd=work, text=True, capture_output=True,
                                input=" ".join(map(str, tags)), timeout=10, check=True)
        require(native.stdout.splitlines() == expected, native.stdout)
        print("runtime dispatch", count, expected)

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

    # Independent bit masks cover both arities, shadowing, sibling overload
    # retention, unknown names, and mismatched construction types.
    def methods(mask, value):
        return "".join(
            f"pub read({args}):int{{return {value+i};}}"
            for i, args in enumerate(["", "int n"]) if mask & (1 << i))

    types = ("Base", "Child")
    for base, child, arity, declared, actual in product(range(4), range(4), range(2), types, types):
        arg = "1" if arity else ""
        source = (f"define class Base as {methods(base, 10)} end "
                  f"define class Child extends Base as {methods(child, 20)} end "
                  f"pub fnc main():int{{let {declared} x=new {actual}();return x.read({arg});}}")
        result = compile_guest(source)
        visible = base if declared == "Base" else base | child
        if declared == "Child" and actual == "Base":
            error = "incompatible receiver"
        elif not visible:
            error = "unknown-method"
        elif not visible & (1 << arity):
            error = "wrong-arity"
        else:
            override = actual == "Child" and child & (1 << arity)
            value = (20 if override else 10) + arity
            target = "Child.read" if override else "Base.read"
            if override or base == 3:
                target += f"$arity{arity}"
            require(result.returncode == 0 and result.stdout and
                    result.stderr.splitlines() == [str(value), target], source + result.stderr)
            continue
        require(result.returncode == 2 and not result.stdout and
                result.stderr.startswith(error + " at byte "), source + result.stderr)
    print("128 closed hierarchy comparisons passed")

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
    hierarchy = """define class Base as
  pub pick():int{return 2;}
  pub pick(int n):int{return n+3;}
end
define class First extends Base as
  pub pick():int{return 10;}
  pub pick(int a,int b):int{return a+b;}
  pub extra():int{return 9;}
end
define class Second extends Base as
  pub pick(int n):int{return n+20;}
end
pub fnc main():int{
  let Base x=new First();
  let Base y=new Second();
  let Base z=new Base();
  return x.pick()+x.pick(1)+y.pick()+y.pick(2)+z.pick(1);
}
"""
    # Construction order and method arity must not leak across siblings.
    concrete = hierarchy.replace("let Base x", "let First x").replace(
        "x.pick()+x.pick(1)+y.pick()+y.pick(2)+z.pick(1)", "x.pick(21,12)+x.extra()")
    inherited = counter.replace("pub fnc main", "define class Child extends Counter as end pub fnc main").replace(
        "new Counter()", "new Child()")
    for source, expected, slots in [
        (hierarchy, 42, [2, 1, 0, 5, 1]),
        (concrete, 42, [3, 4]),
        (inherited, 42, [1, 0]),
        (hierarchy.replace("new First()", "new Base()"), 34, [0, 1, 0, 5, 1]),
        (hierarchy.replace("new Second()", "new First()"), 33, [2, 1, 2, 1, 1]),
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
        if "class Base" in source:
            symbols = ["Base.pick$arity0", "Base.pick$arity1", "First.pick$arity0",
                       "First.pick$arity2", "First.extra$arity0", "Second.pick$arity1"]
            targets = [symbols[index] for index in slots]
        if "class Pair" in source:
            targets = ["Pair.bump" if slot == 0 else "Pair.sum" for slot in slots]
        if "class ValueCell" in source:
            name = "inspect" if "inspect" in source else "read"
            targets = [f"ValueCell.{name}$arity{i}" for i in (0, 1)]
        require(result.returncode == 0 and result.stderr.splitlines() == [str(expected), *targets],
                result.stderr)
        calls = re.findall(r"^\s*callq?\s+\.Lores_fn_([0-9]+)\s*$", result.stdout, re.M)
        entry = 6 if "class Base" in source else 2
        require([int(i) for i in calls if int(i) != entry] == slots, f"unexpected call order {calls}")
        require(not re.search(r"^\s*(?:call|jmp)q?\s+\*", result.stdout, re.M),
                "unexpected indirect transfer")
        (work / "guest.s").write_text(result.stdout)
        for opt in ["-O0", "-O2"]:
            subprocess.run(["g++", opt, f"entry{opt}.o", "guest.s", "-o", "guest"],
                           cwd=work, check=True, timeout=90)
            value = subprocess.check_output(["./guest"], cwd=work, text=True, timeout=5)
            require(value == f"{expected}\n", f"host {opt}: {value!r}")
            print(slots, opt, value.strip())

    require(reordered != pair, "field order control did not change source")
    chain64 = ("define class C0 as pub read():int{return 42;} end " +
               "".join(f"define class C{i} extends C{i-1} as end " for i in range(1, 64)) +
               "pub fnc main():int{let C1 x=new C63();return x.read();}")
    limit = compile_guest(chain64)
    require(limit.returncode == 0 and limit.stderr.splitlines() == ["42", "C0.read"],
            limit.stderr)
    interface = NOMINAL[0][1]
    for source, diagnostic in [
        *mutable_rejections,
        *((src, want) for _, src, want in NOMINAL if isinstance(want, str)),
        (chain64.replace("pub fnc main", "define class C64 extends C63 as end pub fnc main"),
         "class count budget exceeded"),
        (interface.replace("implements Reader", "implements Reader, Reader"), "duplicate implements"),
        (interface.replace("implements Reader", "implements Missing"), "unknown interface"),
        (interface.replace("new Tip()", "new Reader()"), "incompatible receiver"),
        (interface.replace("class Peer", "class Reader"), "duplicate nominal type"),
        (interface.replace("read(int n):int;", "read(int n):int; read(int x):int;"), "duplicate-slot"),
        (interface.replace("Leaf extends Mid", "Leaf extends Tip"), "unsupported base class"),
        (interface.replace("new Tip()", "tag eq 0 ? new Peer() : new Tip()"), "incompatible receiver"),
        (eight.replace("new C7()", "tag eq 9 ? new Base() : new C7()"),
         "receiver choice budget exceeded"),
        (eight.replace("new C6()", "new Missing()"), "incompatible receiver"),
        (triple.replace("new Right()", ""), "unexpected token"),
        (dynamic.replace("x.read(7)", "x.extra()"), "unknown-method"),
        (dynamic.replace("new Right()", "new Missing()"), "incompatible receiver"),
        (dynamic.replace("tag eq 0", "other eq 0"), "unexpected token"),
        (dynamic.replace("Base x=", "Base tag="), "receiver shadows selector"),
        (dynamic.replace("Base x=", "Left x="), "incompatible receiver"),
        (concrete.replace("let First x", "let Base x"), "wrong-arity"),
        (hierarchy.replace("x.pick()", "x.extra()"), "unknown-method"),
        (hierarchy.replace("let Base x", "let Second x"), "incompatible receiver"),
        (hierarchy.replace("extends Base", "extends Other"), "unsupported base class"),
        (hierarchy.replace("class Second", "class First"), "duplicate class"),
        (hierarchy.replace("pub pick():int{return 10;", "pick():int{return 10;"),
         "invalid override visibility"),
        (hierarchy.replace("pub pick():int{return 2;", "pick():int{return 2;"),
         "invalid override visibility"),
        (hierarchy.replace("pub extra()", "pub pick()"), "duplicate-slot"),
        (inherited.replace("Counter as end", "Counter as pub read():int{return self.value;} end"),
         "private inherited field"),
        (inherited.replace("Counter as end", "Counter as pub add(int n):int{return n;} end"),
         "override receiver mismatch"),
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
        (overload.replace("new ValueCell", "new Other"), "incompatible receiver"),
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
