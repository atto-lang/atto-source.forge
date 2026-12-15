#!/usr/bin/env python3
"""Linux x86-64 real separate-object qualification; trusted fixture bindings only."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
CXX = sys.argv[1]
LIB = Path(sys.argv[2]).resolve()

def require(ok, msg):
    if not ok:
        raise RuntimeError(msg)

def run(args, source=None, rc=0):
    p = subprocess.run([str(a) for a in args], input=source, text=True,
                       stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=60)
    require(p.returncode == rc, f"{args}: rc={p.returncode}, expected={rc}\n{p.stderr}")
    return p.stdout

def reject(args, source=None, diagnostic=None):
    p = subprocess.run([str(a) for a in args], input=source, text=True,
                       stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=60)
    require(p.returncode == 1 and not p.stdout and bool(p.stderr),
            f"not a clean rejection: {args}: {p.returncode}, {p.stdout}, {p.stderr}")
    if diagnostic:
        require(diagnostic in p.stderr, f"wrong rejection: {p.stderr}")

def sym(fields):
    return "atto_pkg_v1_" + "_".join(x.encode("ascii").hex() for x in fields) + "_forge_outcome0"

def provider_source(fields, expr):
    return f"namespace {fields[2]};\npub fnc {fields[3]}(): int {{ return {expr}; }}\n"

def consumer_source(expr):
    return f"pub fnc main(): int {{ return {expr}; }}\n"

def binding(alias, fields):
    return ":".join((alias, *fields))

with tempfile.TemporaryDirectory(prefix="forge-qualified-") as td:
    d = Path(td)
    prov, cons = d / "provider", d / "consumer"
    for kind, out in (("provider", prov), ("consumer", cons)):
        run([CXX, "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror",
             "-I", ROOT, "-I", ROOT / "include",
             ROOT / "tests" / f"qualified_{kind}_driver.cpp", LIB, "-pthread", "-o", out])
    def assemble(label, asm):
        source, obj = d / (label + ".s"), d / (label + ".o")
        source.write_text(asm)
        run([CXX, "-c", source, "-o", obj])
        return obj

    def exported(obj):
        return {line.split()[-1] for line in run(["nm", "-g", "--defined-only", obj]).splitlines() if line.split()}

    a = ("Alpha", "1.0", "Calc", "answer")
    b = ("Beta", "1.0", "Calc", "answer")
    a1 = assemble("a", run([prov, *a], provider_source(a, "19")))
    b1 = assemble("b", run([prov, *b], provider_source(b, "23")))
    require(exported(a1) == {sym(a)}, "provider A export inventory")
    require(exported(b1) == {sym(b)}, "provider B export inventory")
    variants = [a, b, ("Alpha", "1.1", "Calc", "answer"),
                ("Alpha", "1.0", "Other", "answer"),
                ("Alpha", "1.0", "Calc", "answer2")]
    names = set()
    for i, fields in enumerate(variants):
        obj = assemble("id" + str(i), run([prov, *fields], provider_source(fields, "7")))
        require(exported(obj) == {sym(fields)}, "identity export mismatch")
        names.update(exported(obj))
    require(len(names) == len(variants), "identity collision")

    src = consumer_source("pkg_a() + pkg_b()")
    ba, bb = binding("pkg_a", a), binding("pkg_b", b)
    asm = run([cons, ba, bb], src)
    require(asm == run([cons, bb, ba], src), "binding-order nondeterminism")
    c = assemble("consumer_unit", asm)
    undefined = {line.split()[-1] for line in run(["nm", "-u", c]).splitlines() if line.split()}
    require({sym(a), sym(b)} <= undefined, "consumer did not import separate provider objects")
    require(exported(c) == {"main"}, "consumer unexpected export")
    exe = d / "guest"
    for objects in ((a1, b1), (b1, a1)):
        run([CXX, c, *objects, "-o", exe])
        require(run([exe], rc=42) == "", "unexpected guest output")
    # A missing or wrong-version provider must fail at actual native link time.
    missing = subprocess.run([CXX, str(c), str(a1), "-o", str(d / "missing")],
                             capture_output=True, text=True, timeout=60)
    require(missing.returncode != 0 and sym(b) in missing.stderr, "missing provider linked")
    wrong = assemble("wrong_version", run([prov, *variants[2]], provider_source(variants[2], "19")))
    bad_link = subprocess.run([CXX, str(c), str(wrong), str(b1), "-o", str(d / "wrong")],
                              capture_output=True, text=True, timeout=60)
    require(bad_link.returncode != 0 and sym(a) in bad_link.stderr, "wrong provider linked")

    # Trusted synthetic provider controls: exercise real emitted consumer adapter.
    single = assemble("single", run([cons, ba], consumer_source("pkg_a()")))
    for tag, effect, expected in ((0, 0, 42), (1, 0, 125), (0, 1, 125), (1, 1, 125)):
        stub = d / "stub.cpp"
        stub.write_text('extern "C" void ' + sym(a) +
                        '(unsigned long long* out) { out[0]=42; out[1]=' +
                        str(tag) + '; out[2]=' + str(effect) + '; }\n')
        run([CXX, single, stub, "-o", exe])
        require(run([exe], rc=expected) == "", "unexpected outcome output")

    for args, inp in (
        ([cons, ba, ba], src),
        ([cons, ba, binding("pkg_b", a)], src),
        ([cons, ba, binding("pkg_a", b)], src),
        ([cons, ba, bb], consumer_source("pkg_a()")),
        ([cons, ba], consumer_source("pkg_missing()")),
        ([cons, "pkg_a:bad"], consumer_source("pkg_a()")),
        ([cons, binding("wrong", a)], consumer_source("wrong()")),
        ([cons, ba], consumer_source("pkg_a(1)")),
        ([prov, *a], "namespace Calc;\nfnc answer(): int { return 19; }\n"),
        ([prov, *a], provider_source(a, "other()")),
        ([prov, *a], provider_source(a, "1 /* comment */ + 2")),
    ):
        reject(args, inp)
print("QUALIFIED_NATIVE_PASS 5 identity exports, 2 link orders, 2 link denials, 4 outcome controls, 11 source denials")
