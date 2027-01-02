#!/usr/bin/env python3
"""`routine`, `void`, statement calls and out-of-line `mtd` in the callable compiler.

Usage: callable_methods_and_void.py PATH_TO_ORESFORGE

Every accepted program runs through `run-calls`. On Linux x86-64 each one is
also compiled with `emit-call-asm`, linked with a C host and run natively.
Elsewhere the native half is reported as not executed.
"""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import platform
import subprocess
import sys
import tempfile

MAX = 9223372036854775807
CLASS = "define class X as\nend\n"
NEW = "val x = new X(); "


def main(body):
    return "pub fnc main(): int { " + body + " }\n"


# name, source, main's value; None means an arithmetic fault must escape.
ACCEPTED = [
    ("void-empty", "fnc hi(int a, bool b) -> void {}\n" + main("hi(1, true); return 42;"), 42),
    ("void-colon", "fnc hi(a: int, b: bool): void {}\n" + main("hi(1, true); return 42;"), 42),
    ("void-return", "fnc hi(): void { return; }\n" + main("hi(); return 42;"), 42),
    ("void-caret", "fnc hi(): void { ^; }\n" + main("hi(); return 42;"), 42),
    ("void-forward", main("hi(); return 42;") + "fnc hi(): void {}\n", 42),
    ("void-named-arguments", "fnc hi(int a, bool b): void {}\n" + main("hi(b: true, a: 1); return 42;"), 42),
    ("void-trailing-local", "fnc hi(int a): void { val n = a + 1; }\n" + main("hi(1); return 42;"), 42),
    ("void-trailing-set", "fnc hi(int a): void { let int n = a; set n <- n + 1; }\n" + main("hi(1); return 42;"), 42),
    ("void-empty-branch", "fnc hi(bool b): void { if b { } else { return; } }\n" + main("hi(true); return 42;"), 42),
    ("void-trailing-guard", "fnc hi(bool b): void { guard b else return; end }\n" + main("hi(false); return 42;"), 42),
    ("void-calls-void", "fnc a(): void {}\nfnc b(): void { a(); a(); }\n" + main("b(); return 42;"), 42),
    ("drop-int", "fnc f(int a): int { return a; }\n" + main("f(7); return 42;"), 42),
    ("drop-bool", "fnc f(int a): bool { return a == 7; }\n" + main("f(7); return 42;"), 42),
    ("between-locals", "fnc hi(int a): void {}\n" + main("val a = 40; hi(a); val b = 2; hi(b); return a + b;"), 42),
    ("between-updates", "fnc hi(int a): void {}\n" + main("let int a = 40; hi(a); set a <- a + 2; hi(a); return a;"), 42),
    ("call-in-branch", "fnc hi(int a): void {}\nfnc f(bool b): int { if b { hi(1); } else { hi(2); return 7; } return 42; }\n"
     + main("return f(true);"), 42),
    ("call-in-branch-else", "fnc hi(int a): void {}\nfnc f(bool b): int { if b { hi(1); } else { hi(2); return 42; } return 7; }\n"
     + main("return f(false);"), 42),
    # The call must really run: its fault is the only thing it can show.
    ("void-fault-escapes", f"fnc hi(int a): void {{ val n = a + 1; }}\n" + main(f"hi({MAX}); return 42;"), None),
    ("dropped-fault-escapes", "fnc f(int a): int { return Integer.div_trunc(1, a); }\n" + main("f(0); return 42;"), None),
    ("argument-fault-escapes", "fnc hi(int a): void {}\n" + main("hi(Integer.div_trunc(1, 0)); return 42;"), None),
    ("branch-not-taken", "fnc f(int a): int { return Integer.div_trunc(1, a); }\nfnc g(bool b): int { if b { f(0); } return 42; }\n"
     + main("return g(false);"), 42),
    ("return-skips-rest", "fnc f(int a): int { return Integer.div_trunc(1, a); }\nfnc g(bool b): void { if b { return; } f(0); }\n"
     + main("g(true); return 42;"), 42),
    ("return-not-taken", "fnc f(int a): int { return Integer.div_trunc(1, a); }\nfnc g(bool b): void { if b { return; } f(0); }\n"
     + main("g(false); return 42;"), None),
    ("routine", "routine pick(a: int, int b) -> int { return a - b; }\n" + main("return pick(50, 8);"), 42),
    ("pub-routine-main", "pub routine main() -> int { return 42; }\n", 42),
    ("routine-in-module", "define module m as pub routine f(int a): int { return a; } end\n" + main("return m.f(42);"), 42),
    ("method", CLASS + "pub mtd (X self) pick(int a, int b): int { return a - b; }\n" + main(NEW + "return x.pick(50, 8);"), 42),
    ("method-name-first", CLASS + "pub mtd (self: X) pick(a: int, b: int) -> int { return a - b; }\n"
     + main("const X x = new X(); return x.pick(b: 8, a: 50);"), 42),
    ("method-bool", CLASS + "pub mtd (X self) is(int a): bool { return a == 1; }\n"
     + main(NEW + "return x.is(1) ? 42 : 0;"), 42),
    ("method-void-statement", CLASS + "pub mtd (X self) hi(): void {}\n" + main(NEW + "x.hi(); return 42;"), 42),
    ("method-before-class", "pub mtd (X self) f(): int { return 42; }\n" + CLASS + main(NEW + "return x.f();"), 42),
    ("method-after-main", CLASS + main(NEW + "return x.f();") + "pub mtd (X self) f(): int { return 42; }\n", 42),
    ("private-through-self", CLASS + "mtd (X self) f(): int { return 42; }\npub mtd (X self) g(): int { return self.f(); }\n"
     + main(NEW + "return x.g();"), 42),
    ("same-name-two-classes", CLASS + "define class Y as end\npub mtd (X self) f(): int { return 40; }\n"
     "pub mtd (Y self) f(): int { return 2; }\n" + main(NEW + "val y = new Y(); return x.f() + y.f();"), 42),
    ("method-and-function-name", CLASS + "fnc f(): int { return 2; }\npub mtd (X self) f(): int { return 40; }\n"
     + main(NEW + "return x.f() + f();"), 42),
    ("closed-class-profile", "define class C as\n  let int v=40;\n  pub mtd(int n):int{return self.v+n;}\nend\n"
     "pub fnc main():int{\n  let C c=new C();\n  return c.mtd(2);\n}\n", 42),
]

REJECTED = [
    ("void-as-return", "fnc hi(): void {}\n" + main("return hi();"), "void call has no value"),
    ("void-as-operand", "fnc hi(): void {}\n" + main("return 0 + hi();"), "void call has no value"),
    ("void-as-argument", "fnc hi(): void {}\nfnc f(int a): int { return a; }\n" + main("return f(hi());"), "void call has no value"),
    ("void-as-local", "fnc hi(): void {}\n" + main("val a = hi(); return 42;"), "void call has no value"),
    ("void-as-unused-forward", main("val a = hi(); return 42;") + "fnc hi(): void {}\n", "void call has no value"),
    ("void-in-dead-function", "fnc hi(): void {}\nfnc f(): int { return hi(); }\n" + main("return 42;"), "void call has no value"),
    ("void-returns-value", "fnc hi(): void { return 1; }\n" + main("hi(); return 42;"), "void callable cannot return a value"),
    ("void-conditional-value", "fnc hi(): void { ^? 1; }\n" + main("hi(); return 42;"), "void callable cannot return a value"),
    ("void-main", "pub fnc main(): void {}\n", "void entry is unsupported"),
    ("void-parameter", "fnc f(void a): int { return 1; }\n" + main("return 42;"), ""),
    ("unreachable-after-return", "fnc hi(): void { return; hi(); }\n" + main("return 42;"), "unexpected token"),
    ("int-needs-return", "fnc f(): int { f(); }\n" + main("return 42;"), "callable path requires terminal return"),
    ("int-needs-value", "fnc f(): int { return; }\n" + main("return 42;"), "expected callable expression"),
    ("call-needs-semicolon", "fnc hi(): void {}\n" + main("hi() return 42;"), "unexpected token"),
    ("unknown-statement-call", main("hi(); return 42;"), "unknown function"),
    ("statement-arity", "fnc hi(int a): void {}\n" + main("hi(); return 42;"), "function arity mismatch"),
    ("statement-argument-type", "fnc hi(int a): void {}\n" + main("hi(true); return 42;"), "Boolean is not an int argument"),
    ("statement-not-call", main("Integer.rem(5, 2); return 42;"), ""),
    ("statement-in-bool-function", "fnc hi(): void {}\nfnc f(): bool { hi(); return true; }\n" + main("return 42;"), "statement call requires an int or void callable"),
    ("dropped-result", "fnc f(): Result<int,Error> { return trap 1; }\n" + main("f(); return 42;"), "cannot drop a Result or Option"),
    ("dropped-option", "fnc f(): Option<int> { return Some(1); }\n" + main("f(); return 42;"), "cannot drop a Result or Option"),
    ("duplicate-routine", "fnc f(int a): int { return a; }\nroutine f(a: int): int { return a; }\n" + main("return 42;"), "duplicate function"),
    ("duplicate-method", CLASS + "pub mtd (X self) f(int a): int { return a; }\npub mtd (X self) f(a: int): int { return a; }\n"
     + main("return 42;"), "duplicate method"),
    ("duplicate-class", CLASS + CLASS + "pub mtd (X self) f(): int { return 1; }\n" + main("return 42;"), "duplicate class"),
    ("class-function-clash", CLASS + "fnc X(): int { return 1; }\npub mtd (X self) f(): int { return 1; }\n" + main("return 42;"), "duplicate class or function name"),
    ("unknown-owner", CLASS + "pub mtd (Y self) f(): int { return 1; }\n" + main("return 42;"), "unknown class"),
    ("unknown-new", CLASS + "pub mtd (X self) f(): int { return 1; }\n" + main("val y = new Y(); return 42;"), "unknown class"),
    ("unknown-method", CLASS + "pub mtd (X self) f(): int { return 1; }\n" + main(NEW + "return x.g();"), "unknown-method"),
    ("other-class-method", CLASS + "define class Y as end\npub mtd (Y self) f(): int { return 1; }\n" + main(NEW + "return x.f();"), "unknown-method"),
    ("private-method", CLASS + "mtd (X self) f(): int { return 1; }\n" + main(NEW + "return x.f();"), "private-access"),
    ("private-other-class", CLASS + "define class Y as end\nmtd (X self) f(): int { return 1; }\n"
     "pub mtd (Y self) g(): int { val x = new X(); return x.f(); }\n" + main("return 42;"), "private-access"),
    ("method-as-function", CLASS + "pub mtd (X self) f(): int { return 1; }\n" + main("return f();"), "unknown function"),
    ("receiver-as-value", CLASS + "pub mtd (X self) f(): int { return 1; }\n" + main(NEW + "return x;"), "unknown parameter"),
    ("receiver-type-mismatch", CLASS + "define class Y as end\npub mtd (X self) f(): int { return 1; }\n"
     + main("val Y x = new X(); return 42;"), "receiver type mismatch"),
    ("receiver-shadows", CLASS + "pub mtd (X self) f(): int { return 1; }\n" + main("val x = 1; val x = new X(); return 42;"), "duplicate receiver local"),
    ("local-shadows-receiver", CLASS + "pub mtd (X self) f(): int { return 1; }\n" + main(NEW + "val x = 1; return 42;"), "duplicate immutable int local"),
    ("self-parameter", CLASS + "pub mtd (X self) f(int self): int { return 1; }\n" + main("return 42;"), "invalid or duplicate parameter"),
    ("self-outside-method", CLASS + "pub mtd (X self) f(): int { return 1; }\n" + main("return self.f();"), "unsupported qualified callable"),
    ("constructor-arguments", CLASS + "pub mtd (X self) f(): int { return 1; }\n" + main("val x = new X(1); return 42;"), "unexpected token"),
    ("class-with-field", "define class X as\n  let int v = 1;\nend\npub mtd (X self) f(): int { return 1; }\n" + main("return 42;"), "E_MTD_CLASS_PROFILE"),
    ("mut-self", CLASS + "pub mtd (mut self: X) f(): int { return 1; }\n" + main("return 42;"), "E_MTD_CLASS_PROFILE"),
    ("method-without-receiver", CLASS + "pub mtd f(): int { return 1; }\n" + main("return 42;"), ""),
    ("void-conditional-effect", "fnc hi(): void {}\n" + main("return true ? hi() : 42;"), ""),
]

# The index commands do not record these declarations, so they must refuse them.
INDEX_REJECTED = [
    ("routine", "routine f(): int { return 1; }\n" + main("return f();")),
    ("void", "fnc hi(): void {}\n" + main("return 42;")),
    ("statement-call", "fnc f(): int { return 1; }\n" + main("f(); return 42;")),
    ("method", CLASS + "pub mtd (X self) f(): int { return 1; }\n" + main("return 42;")),
]

HOST = """#include <stdint.h>
#include <stdio.h>
extern int64_t oresforge_entry(void);
int main(void) { printf("%lld\\n", (long long)oresforge_entry()); return 0; }
"""


def run(*command):
    return subprocess.run([str(part) for part in command], capture_output=True, text=True, timeout=60)


def check_accepted(compiler, native, work, case):
    name, source, expected = case
    path = work / f"{name}.atto"
    path.write_text(source)
    done = run(compiler, "run-calls", path)
    if expected is None:
        if done.returncode == 0 or done.stdout or not any(
                text in done.stderr for text in ("overflow", "division by zero")):
            return f"{name}: run-calls: {done.returncode} {done.stdout!r} {done.stderr!r}"
    elif (done.returncode, done.stdout) != (0, f"{expected}\n"):
        return f"{name}: run-calls: {done.returncode} {done.stdout!r} {done.stderr!r}"
    assembly = run(compiler, "emit-call-asm", "x86_64", path)
    if assembly.returncode or not assembly.stdout:
        return f"{name}: emit-call-asm: {assembly.returncode} {assembly.stderr!r}"
    if not native:
        return None
    (work / f"{name}.s").write_text(assembly.stdout)
    linked = run("cc", work / "host.c", work / f"{name}.s", "-o", work / name)
    if linked.returncode:
        return f"{name}: link: {linked.stderr}"
    guest = run(work / name)
    if expected is None:
        ok = guest.returncode != 0 and not guest.stdout
    else:
        ok = (guest.returncode, guest.stdout) == (0, f"{expected}\n")
    return None if ok else f"{name}: native: {guest.returncode} {guest.stdout!r} {guest.stderr!r}"


def check_rejected(compiler, work, case):
    name, source, diagnostic = case
    path = work / f"reject-{name}.atto"
    path.write_text(source)
    for command in (["run-calls"], ["emit-call-asm", "x86_64"]):
        done = run(compiler, *command, path)
        # A signal is a crash, not a refusal.
        if done.returncode <= 0 or done.stdout or not done.stderr or diagnostic not in done.stderr:
            return f"{name}: {command[0]}: {done.returncode} {done.stdout!r} {done.stderr!r}"
    return None


def check_index(compiler, work, case):
    name, source = case
    path = work / f"index-{name}.atto"
    path.write_text(source)
    done = run(compiler, "index-declaration-rows-v1", path)
    if done.returncode <= 0 or done.stdout or not done.stderr:
        return f"{name}: index-declaration-rows-v1: {done.returncode} {done.stdout!r} {done.stderr!r}"
    return None


def main_check(compiler):
    native = (platform.system(), platform.machine()) == ("Linux", "x86_64")
    with tempfile.TemporaryDirectory() as directory:
        work = Path(directory)
        (work / "host.c").write_text(HOST)
        with ThreadPoolExecutor(max_workers=min(4, os.cpu_count() or 1)) as pool:
            accepted = list(pool.map(lambda case: check_accepted(compiler, native, work, case), ACCEPTED))
            rejected = list(pool.map(lambda case: check_rejected(compiler, work, case), REJECTED))
            index = list(pool.map(lambda case: check_index(compiler, work, case), INDEX_REJECTED))
    failures = [failure for failure in accepted + rejected + index if failure]
    for failure in failures:
        print("FAIL", failure)
    print(f"CALLABLE_METHODS_AND_VOID accepted={accepted.count(None)}/{len(ACCEPTED)} "
          f"rejected={rejected.count(None)}/{len(REJECTED)} "
          f"index_rejected={index.count(None)}/{len(INDEX_REJECTED)} "
          f"native={'x86_64' if native else 'NOT_EXECUTED'}")
    return 1 if failures else 0


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    raise SystemExit(main_check(Path(sys.argv[1]).resolve()))
