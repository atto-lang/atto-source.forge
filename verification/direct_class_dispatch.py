"""Linux x86-64 Forge direct class regression. Run with python3 verification/direct_class_dispatch.py."""
from pathlib import Path
import platform
import re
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

    counter = CASES["direct-counter"]
    overload = CASES["direct-overload"]
    reverse = overload.replace("  pub read():int{return self.value;}\n", "").replace(
        "\nend", "\n  pub read():int{return self.value;}\nend")
    for source, expected, slots in [
        (reverse, 42, [1, 0]),
        (counter, 42, [1, 0]),
        (overload, 42, [0, 1]),
        (counter.replace("c.add(2);", "c.add(7); c.add(-4);"), 43, [1, 1, 0]),
        (overload.replace("read", "inspect").replace("b.inspect(2)", "b.inspect(9)"),
         49, [0, 1]),
    ]:
        result = compile_guest(source)
        targets = ["Counter.add"] * (len(slots)-1) + ["Counter.read"]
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

    for source, diagnostic in [
        (CASES["reject-private-access"], "private-access"),
        (CASES["reject-wrong-arity"], "wrong-arity"),
        (CASES["reject-missing-method"], "unknown-method"),
        (CASES["reject-duplicate-slot"], "duplicate-slot"),
        (counter.replace("self.value=self.value+n", "self.value=self.other+n"), "unexpected token"),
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
