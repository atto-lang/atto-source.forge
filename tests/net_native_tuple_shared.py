#!/usr/bin/env python3
"""Run the exact shared scalar tuple corpus through the real compiler."""
import argparse
import hashlib
import json
import pathlib
import subprocess
import tempfile

p = argparse.ArgumentParser()
p.add_argument("--compiler", required=True, type=pathlib.Path)
p.add_argument("--cxx", required=True)
p.add_argument("--include", required=True, type=pathlib.Path)
p.add_argument("--opt", choices=["O0","O2"], required=True)
a = p.parse_args()
compiler = str(a.compiler.resolve(strict=True))
root = pathlib.Path(__file__).resolve().parent
data = (root / "fixtures/net-native-tuple-corpus-v1.json").read_bytes()
assert hashlib.sha1(b"blob " + str(len(data)).encode() + b"\0" + data).hexdigest() == "d9c3aa4bdb6df10b0a97d384fc5a0d9e7ab09aec"
corpus = json.loads(data)
assert corpus["schema"] == "atto.net.scalar-tuple-guest.v1"
assert [len(corpus[k]) for k in ("positive","negative","overflow")] == [13,8,2]
def run(*cmd):
    return subprocess.run(cmd, capture_output=True, timeout=60)
with tempfile.TemporaryDirectory(prefix="atto-shared-tuple-") as tmp:
    d = pathlib.Path(tmp)
    for kind in ("positive", "negative", "overflow"):
        for row in corpus[kind]:
            source = d / (row["id"] + ".atto")
            source.write_bytes(row["source"].encode())
            assert source.read_bytes() == row["source"].encode()
            cpp, exe = source.with_suffix(".cpp"), source.with_suffix(".elf")
            result = run(compiler, str(source), "-o", str(cpp))
            if kind == "negative":
                assert result.returncode == 2 and not result.stdout and result.stderr, (row["id"], result)
                assert not cpp.exists() and not cpp.with_suffix(".cpp.part").exists()
            else:
                assert result.returncode == 0 and not result.stdout and not result.stderr and cpp.is_file(), (row["id"], result)
                built = run(a.cxx, "-std=c++20", "-" + a.opt, "-Wall", "-Wextra", "-Werror", "-pedantic", "-I", str(a.include.resolve()), str(cpp), "-o", str(exe))
                assert built.returncode == 0, (row["id"], built)
                assert exe.read_bytes()[:4] == b"\x7fELF"
                guest = run(str(exe))
                if kind == "positive":
                    assert (guest.returncode, guest.stdout, guest.stderr) == (0, (str(row["expected"]) + "\n").encode(), b""), (row["id"], guest)
                else:
                    assert (guest.returncode, guest.stdout, guest.stderr) == (70, b"", b"E_OVERFLOW\n"), (row["id"], guest)
            print("SHARED_TUPLE_PASS", kind, row["id"], hashlib.sha256(source.read_bytes()).hexdigest(), flush=True)
print("SHARED_TUPLE_CORPUS_PASS positive=13 negative=8 overflow=2")
