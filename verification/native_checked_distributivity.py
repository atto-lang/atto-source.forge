"""Check actual Forge interpreter and native guests against checked distributivity.
No reassociation or distributive rewrite may erase an intermediate overflow.
This checks effect category, not first-fault source ordinal.
"""
import argparse
from itertools import product
from pathlib import Path
import shutil
import tempfile

from native_call_executable import build, execute, require

LO = -(1 << 63)
HI = (1 << 63) - 1
VALUES = (LO, LO + 1, -2, -1, 0, 1, 2, HI - 1, HI)
OVERFLOW = (0, 0, 65537)


def fits(value):
    return LO <= value <= HI


def expected(a, b, c, expanded):
    if expanded:
        left, right = a * b, a * c
        if not fits(left) or not fits(right):
            return OVERFLOW
        total = left + right
    else:
        inner = b + c
        if not fits(inner):
            return OVERFLOW
        total = a * inner
    return (total, 0, 0) if fits(total) else OVERFLOW


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--compiler", required=True)
    compiler = str(Path(parser.parse_args().compiler).resolve(strict=True))
    cc = shutil.which("cc")
    require(bool(cc), "C linker unavailable")
    triples = tuple(product(VALUES, repeat=3))
    factored_only = sum(expected(*v, False)[2] == 0 and expected(*v, True)[2] != 0 for v in triples)
    expanded_only = sum(expected(*v, True)[2] == 0 and expected(*v, False)[2] != 0 for v in triples)
    returned = trapped = checks = 0
    with tempfile.TemporaryDirectory(prefix="forge-distributivity-") as tmp:
        root = Path(tmp)
        for expanded, expression in ((False, "a*(b+c)"), (True, "(a*b)+(a*c)")):
            source = "pub fnc main(int a,int b,int c):int{return " + expression + ";}\n"
            file, exe, _ = build(compiler, cc, root, expression, source, 3)
            require(file.read_text() == source, "source changed")
            for args in triples:
                outcome = expected(*args, expanded)
                want = (" ".join(map(str, outcome)) + "\n").encode()
                argv = list(map(str, args))
                for label, command in (
                    ("interpreter", [compiler, "run-effect-calls", str(file), *argv]),
                    ("native", [str(exe), "--effect", *argv]),
                ):
                    result = execute(command, root)
                    require((result.returncode, result.stdout, result.stderr) == (0, want, b""),
                            f"{label}: {expression} {args}: expected {want!r}; "
                            f"got {result.returncode} {result.stdout!r} {result.stderr!r}")
                    checks += 1
                returned += outcome[2] == 0
                trapped += outcome[2] != 0
    require(len(triples) == 729 and checks == 2916 and returned + trapped == 1458
            and returned > 0 and trapped > 0 and factored_only > 0 and expanded_only > 0,
            "incomplete coverage")
    print(f"FORGE_NATIVE_DISTRIBUTIVITY_PASS returned={returned} trapped={trapped} "
          f"factored_only={factored_only} expanded_only={expanded_only} executions={checks}")


if __name__ == "__main__":
    main()
