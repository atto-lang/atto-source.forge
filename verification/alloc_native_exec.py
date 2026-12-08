#!/usr/bin/env python3
"""Execute Forge's isolated Point source slice as real x86-64 ELF code.

The test links the emitted assembly and observes malloc/free via GNU ld --wrap.
This is *not* a claim that the general Oreslang frontend or other backends
implement allocation elimination.
"""
import argparse
import os
from pathlib import Path
import platform
import shutil
import signal
import subprocess
import tempfile

DRIVER = r"""
#include <errno.h>
#include <limits.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern long long oresforge_alloc_entry(long long, long long);
void *__real_malloc(size_t size);
void __real_free(void *ptr);
static volatile unsigned long observed_malloc;
static volatile unsigned long observed_free;
static volatile int observing;

void *__wrap_malloc(size_t size) {
    if (observing) ++observed_malloc;
    return __real_malloc(size);
}
void __wrap_free(void *ptr) {
    if (observing) ++observed_free;
    __real_free(ptr);
}
static int parse_i64(const char *text, long long *out) {
    char *end = NULL;
    errno = 0;
    long long value = strtoll(text, &end, 10);
    if (errno || !text[0] || !end || *end) return 0;
    *out = value;
    return 1;
}
int main(int argc, char **argv) {
    long long left = 0, right = 0;
    if (argc != 3 || !parse_i64(argv[1], &left) ||
        !parse_i64(argv[2], &right)) return 84;
    observed_malloc = observed_free = 0;
    observing = 1;
    const long long value = oresforge_alloc_entry(left, right);
    observing = 0;
    if (printf("%lld|%lu|%lu\n", value,
               observed_malloc, observed_free) < 0) return 85;
    return 0;
}
"""

def source(x="a", y="b", result="p.x + p.y"):
    return (
        "define struct Point as\n"
        "  int x\n"
        "  int y\n"
        "end\n"
        "define pub fnc main(a:int,b:int):int {\n"
        f"  let p = Point {{ x: {x}, y: {y} }};\n"
        f"  return {result};\n"
        "}\n"
    )

def command(argv, timeout=15, *, compiler=False):
    env = os.environ.copy()
    if compiler:
        # CI and developer shells may set unrelated Oreslang flags; validate
        # only the explicit per-case policy being exercised by this test.
        for key in ("ORES_OPT_ESCAPE", "ORES_JIT", "ORES_OPT_ESCAPE_REPORT"):
            env.pop(key, None)
    return subprocess.run(argv, text=True, capture_output=True, check=False,
                          timeout=timeout, env=env)

def check(ok, description):
    if not ok:
        raise AssertionError(description)

def emit(compiler, src, safe):
    # Auto is deliberately safe for this closed profile; the baseline must
    # explicitly request off, otherwise the comparison tests safe against safe.
    argv = [compiler, "--opt-escape=" + ("safe" if safe else "off"),
            "emit-alloc-asm", "x86_64", str(src)]
    p = command(argv, compiler=True)
    check(p.returncode == 0 and p.stdout and not p.stderr,
          f"compiler emission failed: {argv!r}: {p!r}")
    text = p.stdout
    check(".globl oresforge_alloc_entry" in text and
          "jo .Loresforge_alloc_overflow" in text,
          "emitted asm lacks symbol or checked add overflow")
    # Make accidental dead-branch, no-op promotion fail explicitly.
    check(("call malloc@PLT" in text) != safe, "unexpected malloc emission")
    check(("call free@PLT" in text) != safe, "unexpected free emission")
    return text

def link(cc, folder, asm, tag):
    assembly = folder / (tag + ".s")
    assembly.write_text(asm, encoding="utf-8")
    exe = folder / (tag + ".exe")
    p = command([cc, "-std=c11", "-O0", "-Wall", "-Wextra", "-Werror",
                 str(folder / "driver.c"), str(assembly),
                 "-Wl,--wrap=malloc", "-Wl,--wrap=free", "-o", str(exe)])
    check(p.returncode == 0, f"native assembly/link failed: {p.stderr}")
    return exe

def result(exe, a, b):
    return command([str(exe), str(a), str(b)])

def negative_compilation(compiler, folder):
    wrong = [
        ("escape-by-return", source(result="p"), "unsupported allocation source grammar"),
        ("extra-statement", source().replace("return p.x", "p.x; return p.x"),
         "unsupported allocation source grammar"),
        ("foreign-call", source(x="read_env()"), "invalid allocation initializer"),
        ("unknown-field", source(result="p.z + p.x"), "unsupported allocation field read"),
        ("wrong-layout", source().replace("int y", "int z"), "unsupported allocation source grammar"),
        ("non-ascii", source().replace("Point", "Pöint"), "unsupported allocation source character"),
        ("suspend", source(result="await p.x + p.y"), "unsupported allocation source grammar"),
        ("trailing-expr", source() + "\n0\n", "unexpected trailing allocation"),
        ("shadow-parameter", source().replace("let p =", "let a ="),
         "allocation local shadows parameter"),
    ]
    for name, text, diagnostic in wrong:
        case = folder / (name + ".ores")
        case.write_text(text, encoding="utf-8")
        for safe in (False, True):
            argv = [compiler, "--opt-escape=" + ("safe" if safe else "off"),
                    "emit-alloc-asm", "x86_64", str(case)]
            p = command(argv, compiler=True)
            check(p.returncode == 1 and not p.stdout and
                  "oresforge:" in p.stderr and diagnostic in p.stderr,
                  f"unsafe source emitted assembly or rejected for wrong reason: {name} safe={safe} {p!r}")

    invalid = folder / "not-here.ores"
    # A missing file by itself also produces exit 1. Require the intended
    # policy/architecture diagnostic so "failure for the wrong reason" cannot
    # falsely certify unsupported optimization admission.
    for args, diagnostic in (
        (["--opt-escape=safe", "run", str(invalid)],
         "verified escape optimization not implemented"),
        (["--opt-escape=safe", "ir-alloc", str(invalid)],
         "verified escape optimization not implemented"),
        (["--opt-escape=speculative", "emit-alloc-asm", "x86_64", str(invalid)],
         "requires --jit=on"),
        (["--jit=on", "emit-alloc-asm", "x86_64", str(invalid)],
         "Forge has no executable JIT"),
        (["--opt-escape=safe", "emit-alloc-asm", "arm64", str(invalid)],
         "allocation native profile supports only x86_64"),
    ):
        p = command([compiler, *args], compiler=True)
        check(p.returncode == 1 and not p.stdout and
              "oresforge:" in p.stderr and diagnostic in p.stderr,
              f"failed to reject unsupported feature for expected reason: {args}: {p!r}")

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--compiler", type=Path, required=True)
    args = parser.parse_args()
    machine = platform.machine().lower()
    check(platform.system() == "Linux" and machine in ("x86_64", "amd64"),
          "allocation ELF execution requires Linux x86_64")
    compiler = str(args.compiler.resolve(strict=True))
    cc = os.environ.get("CC", "cc")
    check(shutil.which(cc) is not None, "missing Linux C compiler/linker")
    with tempfile.TemporaryDirectory(prefix="oresforge-alloc-native-") as d:
        folder = Path(d)
        (folder / "driver.c").write_text(DRIVER, encoding="utf-8")
        # Each source is parsed by the actual compiler from a real file,
        # not a pre-built assembly fixture.
        cases = (
            ("params", source(), [(10, 20, 30), (-30, 7, -23),
                                (0, 0, 0), (2**63 - 2, 1, 2**63 - 1),
                                (-(2**63), 0, -(2**63))]),
            ("reversed", source(result="p.y + p.x"),
             [(99, -5, 94), (0, 1, 1)]),
            ("repeated-field", source(result="p.x + p.x"),
             [(13, 5, 26), (-8, 1, -16)]),
            ("repeated-y", source(result="p.y + p.y"),
             [(99, -5, -10), (0, 1, 2), (2**62 - 1, 0, 0)]),
            ("swapped-and-repeated", source(x="b", y="a",
                                             result="p.x + p.x"),
             [(10, 20, 40), (-30, 7, 14), (0, -8, -16)]),
            ("literal", source(x="7", y="35"),
             [(10, 20, 42), (-11, 200, 42)]),
        )
        evaluations = 0
        for case_id, text, vectors in cases:
            src = folder / (case_id + ".ores")
            src.write_text(text, encoding="utf-8")
            ir = command([compiler, "ir-alloc", str(src)], compiler=True)
            check(ir.returncode == 0 and not ir.stderr and
                  "alloc Point[2]" in ir.stdout and "ret add.i64.checked" in ir.stdout,
                  f"typed allocation IR not admitted: {case_id}")
            baseline = link(cc, folder, emit(compiler, src, False), case_id + "-off")
            optimized = link(cc, folder, emit(compiler, src, True), case_id + "-safe")
            for a, b, expected in vectors:
                left = result(baseline, a, b)
                right = result(optimized, a, b)
                check(left.returncode == right.returncode == 0,
                      f"native run failed: {case_id} {(a,b)} {left!r} {right!r}")
                check(left.stdout == f"{expected}|1|1\n" and
                      right.stdout == f"{expected}|0|0\n",
                      f"heap/optimized discrepancy: {case_id} {(a,b)} "
                      f"{left.stdout!r} vs {right.stdout!r}")
                evaluations += 1
            # Both paths must trap on signed i64 overflow rather than wrap.
            overflow_pairs = {
                "params": ((2**63 - 1, 1), (-(2**63), -1)),
                "reversed": ((2**63 - 1, 1), (-(2**63), -1)),
                "repeated-field": ((2**63 - 1, 0), (-(2**63), 0)),
                "repeated-y": ((0, 2**63 - 1), (0, -(2**63))),
                "swapped-and-repeated": ((0, 2**63 - 1), (0, -(2**63))),
                "literal": (),
            }
            for a, b in overflow_pairs[case_id]:
                baseline_overflow = result(baseline, a, b)
                optimized_overflow = result(optimized, a, b)
                check(baseline_overflow.returncode == -signal.SIGILL and
                      optimized_overflow.returncode == -signal.SIGILL and
                      not baseline_overflow.stdout and not optimized_overflow.stdout,
                      f"overflow not trapped: {case_id} {(a, b)}: "
                      f"{baseline_overflow!r} {optimized_overflow!r}")
        negative_compilation(compiler, folder)
    print(f"native heap-vs-scalar equivalence passed ({evaluations} vectors; "
          "observed malloc/free 1/1 vs 0/0; overflow & negative admission)")

if __name__ == "__main__":
    main()
