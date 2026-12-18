"""Actual Forge source -> assembly -> native guest differential test.
The mathematical oracle preserves each intermediate overflow, not just the sum.
The native effect ABI reports overflow identity, not source operation ordinal.
"""
import argparse
from itertools import product
from pathlib import Path
import shutil
import tempfile

from native_call_executable import build, execute, require

LO = -(1 << 63)
HI = (1 << 63) - 1
VALUES = (LO, LO + 1, -1, 0, 1, HI - 1, HI)


def expected(a, b, c, right):
    prefix = b + c if right else a + b
    if not LO <= prefix <= HI:
        return (0, 0, 65537)
    total = a + b + c
    return (total, 0, 0) if LO <= total <= HI else (0, 0, 65537)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--compiler", required=True)
    compiler = str(Path(parser.parse_args().compiler).resolve(strict=True))
    cc = shutil.which("cc")
    require(bool(cc), "C linker unavailable")
    returned = trapped = differs = checks = 0
    for a, b, c in product(VALUES, repeat=3):
        differs += expected(a, b, c, False) != expected(a, b, c, True)
    with tempfile.TemporaryDirectory(prefix="forge-reassociation-") as temp:
        root = Path(temp)
        for right, expression in ((False, "(a+b)+c"), (True, "a+(b+c)")):
            source = "pub fnc main(int a,int b,int c):int{return " + expression + ";}\n"
            file, exe, _ = build(compiler, cc, root, expression, source, 3)
            require(file.read_text() == source, "source changed")
            for args in product(VALUES, repeat=3):
                outcome = expected(*args, right)
                want = (" ".join(map(str, outcome)) + "\n").encode()
                argv = list(map(str, args))
                for label, command in (
                    ("interpreter", [compiler, "run-effect-calls", str(file), *argv]),
                    ("native", [str(exe), "--effect", *argv]),
                ):
                    result = execute(command, root)
                    require((result.returncode, result.stdout, result.stderr) == (0, want, b""),
                            f"{label}: {expression} {args} expected {want!r}; "
                            f"got {result.returncode} {result.stdout!r} {result.stderr!r}")
                    checks += 1
                returned += outcome[2] == 0
                trapped += outcome[2] != 0
    require(returned + trapped == 686 and checks == 1372 and differs > 0
            and returned > 0 and trapped > 0, "incomplete coverage")
    print(f"FORGE_NATIVE_REASSOCIATION_PASS returned={returned} trapped={trapped} "
          f"different_grouping={differs} executions={checks}")


if __name__ == "__main__":
    main()
