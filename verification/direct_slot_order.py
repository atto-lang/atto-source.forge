"""Linux x86-64 scalar Forge dispatch regression. Run with python3 verification/direct_slot_order.py."""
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
        std::cout << oresforge::calls::emit_asm(module, oresforge::Arch::X86_64);
    } catch (const std::exception& e) {
        std::cerr << e.what() << "\n";
        return 2;
    }
}
'''
GUEST = """fnc inc(n:int):int{return n+1;}
fnc twice(n:int):int{return n*2;}
fnc main():int{return EXPR+1;}
"""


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

    def compile_guest(expr):
        return subprocess.run(["./bridge"], cwd=work, text=True, timeout=10,
                              capture_output=True, input=GUEST.replace("EXPR", expr))

    for expr, expected, slots in [("inc(twice(20))", 42, ["1", "0"]),
                                  ("twice(inc(20))", 43, ["0", "1"])]:
        result = compile_guest(expr)
        require(result.returncode == 0 and result.stderr == f"{expected}\n", result.stderr)
        calls = re.findall(r"^\s*callq?\s+\.Lores_fn_([01])\s*$", result.stdout, re.M)
        require(calls == slots, f"{expr}: unexpected scalar call order {calls}")
        require(not re.search(r"^\s*(?:call|jmp)q?\s+\*", result.stdout, re.M),
                "unexpected indirect transfer")
        (work / "guest.s").write_text(result.stdout)
        for opt in ["-O0", "-O2"]:
            subprocess.run(["g++", opt, "entry.cpp", "guest.s", "-o", "guest"],
                           cwd=work, check=True, timeout=30)
            value = subprocess.check_output(["./guest"], cwd=work, text=True, timeout=5)
            require(value == f"{expected}\n", f"{expr} at host {opt}: {value!r}")
            print(expr, opt, value.strip())

    for expr, diagnostic in [("inc()", "function arity mismatch"),
                             ("twice(20,1)", "function arity mismatch"),
                             ("missing(20)", "unknown function at byte ")]:
        result = compile_guest(expr)
        require(result.returncode == 2 and not result.stdout and
                result.stderr.startswith(diagnostic), f"{expr}: {result.stderr!r}")
        print(expr, result.stderr.strip())


if __name__ == "__main__":
    require((platform.system(), platform.machine()) == ("Linux", "x86_64"),
            "requires Linux x86-64")
    with tempfile.TemporaryDirectory() as tmp:
        check(Path(tmp))
