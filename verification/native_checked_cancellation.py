"""Candidate Forge guest differential; --oracle-only never claims guest execution."""
import argparse
from itertools import product
from pathlib import Path
import shutil
import tempfile

LO, HI = -(1 << 63), (1 << 63) - 1
VALUES = (LO, LO + 1, -2, -1, 0, 1, 2, HI - 1, HI)
OVERFLOW = (0, 0, 65537)


def expected(a, b, subtract_first, lo=LO, hi=HI):
    intermediate = a - b if subtract_first else a + b
    return (a, 0, 0) if lo <= intermediate <= hi else OVERFLOW


def independent(a, b, subtract_first, lo, hi):
    # Evaluate both operations explicitly; never simplify away a checked step.
    first = a - b if subtract_first else a + b
    if not lo <= first <= hi:
        return OVERFLOW
    second = first + b if subtract_first else first - b
    return (second, 0, 0) if lo <= second <= hi else OVERFLOW


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def oracle_test():
    cases = 0
    for lo, hi, values in ((-128, 127, range(-128, 128)), (LO, HI, VALUES)):
        for subtract_first, a, b in product((False, True), values, values):
            require(expected(a, b, subtract_first, lo, hi) ==
                    independent(a, b, subtract_first, lo, hi), "oracle disagreement")
            cases += 1
    require(cases == 131234, "incomplete oracle coverage")
    require(expected(HI, 1, False) == OVERFLOW and expected(LO, 1, True) == OVERFLOW,
            "unguarded cancellation mutants survived")
    print(f"CANCELLATION_ORACLE_ONLY comparisons={cases} mutations=2")


def main():
    parser = argparse.ArgumentParser()
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--compiler")
    mode.add_argument("--oracle-only", action="store_true")
    options = parser.parse_args()
    oracle_test()
    if options.oracle_only:
        return
    from native_call_executable import build, execute
    compiler = str(Path(options.compiler).resolve(strict=True))
    cc = shutil.which("cc")
    require(bool(cc), "C linker unavailable")
    checks = returned = trapped = 0
    with tempfile.TemporaryDirectory(prefix="forge-cancellation-") as tmp:
        root = Path(tmp)
        for subtract_first, expression in ((False, "(a+b)-b"), (True, "(a-b)+b")):
            source = "pub fnc main(int a,int b):int{return " + expression + ";}\n"
            file, exe, _ = build(compiler, cc, root, "cancel-sub" if subtract_first else "cancel-add", source, 2)
            require(file.read_text() == source, "source changed")
            for a, b in product(VALUES, repeat=2):
                outcome = expected(a, b, subtract_first)
                want = (" ".join(map(str, outcome)) + "\n").encode()
                argv = [str(a), str(b)]
                for label, command in (("interpreter", [compiler, "run-effect-calls", str(file), *argv]),
                                       ("native", [str(exe), "--effect", *argv])):
                    result = execute(command, root)
                    require((result.returncode, result.stdout, result.stderr) == (0, want, b""),
                            f"{label}: {expression} {argv}: expected {want!r}, got {result!r}")
                    checks += 1
                    returned += outcome[2] == 0
                    trapped += outcome[2] != 0
    require((checks, returned, trapped) == (324, 244, 80), "incomplete guest coverage")
    print(f"FORGE_NATIVE_CANCELLATION_PASS executions={checks} returned={returned} trapped={trapped}")


if __name__ == "__main__":
    main()
