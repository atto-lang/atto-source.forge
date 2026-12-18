#!/usr/bin/env python3
"""Test real Forge executable check transport; no guest result or artifact from check."""
import pathlib
import subprocess
import sys
import tempfile

compiler = pathlib.Path(sys.argv[1]).resolve(strict=True)
with tempfile.TemporaryDirectory(prefix="forge-check-") as temp:
    root = pathlib.Path(temp)
    fixtures = {
        "valid.atto": "pub fnc main(): int { return 42; }",
        "invalid.atto": "pub fnc main(): int { return true; }",
        "overflow.atto": "pub fnc main(): int { return 9223372036854775807 + 1; }",
        "actor.atto": "define actor Worker as end",
    }
    for name, source in fixtures.items():
        (root / name).write_text(source, encoding="utf-8")
    def run(*args):
        return subprocess.run([str(compiler), *args], cwd=root, capture_output=True, timeout=15)
    for name in fixtures:
        direct = run("check", name)
        actual = run("--permission-check=runtime", "--check", name)
        wanted = 0 if name == "valid.atto" else 2
        if actual.returncode != wanted or actual.stdout or actual.stderr != direct.stderr:
            raise RuntimeError(f"{name}: {actual!r}, direct={direct!r}")
        if direct.returncode != (0 if wanted == 0 else 1):
            raise RuntimeError(f"unexpected legacy status: {direct!r}")
    for args in [
        ("--check", "missing.atto"), ("--check", "valid.atto", "--out", "out"),
        ("run", "valid.atto"), ("--allow-all", "--check", "valid.atto"),
        ("--permission-check=runtime", "--check", "valid.atto"),
    ]:
        result = run("--permission-check=runtime", *args)
        if result.returncode != 2 or result.stdout:
            raise RuntimeError(f"unexpected invocation status: {result!r}")
    if sorted(p.name for p in root.iterdir()) != sorted(fixtures):
        raise RuntimeError("check created artifacts")
print("FORGE_CHECK_TRANSPORT_PASS")
