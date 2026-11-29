"""Host facts-v1 adapter for checked Forge native-call declaration rows."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tempfile

from static_facts_v0 import exact_source

NAME = re.compile(r"[A-Za-z_][A-Za-z0-9_]{0,127}", re.ASCII)
COMPONENT = re.compile(r"[A-Za-z0-9_.-]+", re.ASCII)


def unit_ok(unit):
    return (isinstance(unit, str) and 6 <= len(unit) <= 512
            and unit.endswith(".atto")
            and all(p not in (".", "..") and COMPONENT.fullmatch(p)
                    for p in unit.split("/")))


def facts(source, unit, rows):
    if not unit_ok(unit):
        raise ValueError("invalid logical .atto unit")
    if len(source) > 1048576 or source.startswith(b"\xef\xbb\xbf") or b"\0" in source:
        raise ValueError("invalid exact-byte source")
    text = source.decode("utf-8", errors="strict")
    if len(rows) > 1048576 or not rows.endswith(b"\n"):
        raise ValueError("invalid declaration stream size or framing")
    lines = iter(rows[:-1].decode("ascii", errors="strict").split("\n"))
    records = [dict(kind="unit", schema="atto-index-facts-v1", unit=unit,
                    source_sha256=hashlib.sha256(source).hexdigest(),
                    compiler="atto-source.forge", compiler_version="forge-native-declarations-v1",
                    compiler_git_sha=None, outcome="accepted", diagnostic=None,
                    precision="none", lines=text.count("\n") + int(bool(text) and not text.endswith("\n")))]
    seen = set()
    for row in lines:
        f = row.split("\t")
        if (len(f) != 4 or f[0] != "F" or not NAME.fullmatch(f[1])
                or not re.fullmatch(r"0|[1-9][0-9]{0,2}", f[2])
                or f[3] not in ("int", "bool")):
            raise ValueError("invalid compiler declaration row")
        _, name, arity, ret = f
        arity = int(arity)
        if arity > 128 or name in seen or len(seen) >= 512:
            raise ValueError("ambiguous or oversized function inventory")
        if name=="main" and (arity!=0 or ret!="int"):
            raise ValueError("invalid root entry")
        seen.add(name)
        identity = f"{name}/{arity}"
        records.append(dict(kind="function", id=identity, qname=name, arity=arity,
                            owner="top", ret=ret, suspends=False, line=0, col=0,
                            end_line=0, coverage="partial",
                            gaps=["body-not-exported", "spans-not-exported"], rejected=None))
        params = set()
        for i in range(arity):
            p = next(lines, "").split("\t")
            if len(p) != 2 or p[0] != "P" or not NAME.fullmatch(p[1]) or p[1] in params:
                raise ValueError("invalid compiler parameter row")
            param = p[1]
            params.add(param)
            records.append({"kind": "binding", "id": f"{identity}#{param}@0",
                            "fn": identity, "name": param, "type": "int", "mutable": False,
                            "role": "param", "param_index": i, "line": 0, "col": 0})
    if "main" not in seen:
        raise ValueError("missing compiler entry")
    return "".join(json.dumps(r, separators=(",", ":")) + "\n" for r in records)


def run(compiler, source, unit):
    if not unit_ok(unit):
        raise ValueError("invalid logical .atto unit")
    data = exact_source(source)
    if len(data) > 1048576 or data.startswith(b"\xef\xbb\xbf") or b"\0" in data:
        raise ValueError("invalid exact-byte source")
    data.decode("utf-8", errors="strict")
    with tempfile.TemporaryDirectory(prefix="forge-index-v1-") as directory:
        staged = Path(directory) / "unit.atto"
        staged.write_bytes(data)
        staged.chmod(0o400)
        result = subprocess.run([str(compiler.resolve(strict=True)), "index-declaration-rows-v1",
                                 str(staged)], capture_output=True, timeout=30, check=True)
        if result.stderr:
            raise ValueError("unexpected compiler diagnostic")
        if staged.read_bytes() != data:
            raise ValueError("compiler changed staged source")
        return facts(data, unit, result.stdout)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--compiler", type=Path, required=True)
    p.add_argument("--source", type=Path, required=True)
    p.add_argument("--unit", required=True)
    args = p.parse_args()
    print(run(args.compiler, args.source, args.unit), end="")


if __name__ == "__main__":
    main()
