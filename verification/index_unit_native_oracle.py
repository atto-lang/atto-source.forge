"""Finite native helper refinement against independent strict Unicode semantics.

No assert statements: optimized Python runs the same checks. This is
metadata validation, not filesystem resolution or guest execution.
"""
import itertools
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unicodedata


def oracle(raw):
    try:
        text = raw.decode("utf-8", "strict")
    except UnicodeDecodeError:
        return False
    return (all(part not in ("", ".", "..") for part in text.split("/"))
            and all(unicodedata.category(c) != "Cc" and c not in ":\\"
                    for c in text))


def vectors():
    for cp in range(0x110000):
        yield b"src/" + chr(cp).encode("utf-8", "surrogatepass") + b".atto"
    for size in (1, 2):
        for raw in itertools.product(range(256), repeat=size):
            yield b"a" + bytes(raw) + b"z"
    alphabet = b"a1./-_:\\\n"
    for size in range(5):
        for raw in itertools.product(alphabet, repeat=size):
            yield bytes(raw)
    for text in ("logical", "main.ores", "src/日本😀", 'src/a"b',
                 "src/a b", "é"*510 + ".atto", "x"*4096):
        yield text.encode("utf-8")


def main():
    driver = str(Path(sys.argv[1]).resolve())
    expected = bytearray()
    with tempfile.TemporaryDirectory() as d:
        data = Path(d) / "units.bin"
        with data.open("wb") as stream:
            for raw in vectors():
                stream.write(struct.pack("<I", len(raw)))
                stream.write(raw)
                expected.append(ord("1") if oracle(raw) else ord("0"))
        actual = subprocess.check_output([driver, str(data)], timeout=90)
        if len(actual) != len(expected):
            raise RuntimeError(("native output count", len(actual), len(expected)))
        if actual != expected:
            index = next(i for i, pair in enumerate(zip(actual, expected))
                         if pair[0] != pair[1])
            raw = next(itertools.islice(vectors(), index, None))
            raise RuntimeError(("native logical-unit mismatch", index, raw.hex(),
                                actual[index], expected[index]))
    print("FORGE_INDEX_UNIT_NATIVE_ORACLE_PASS "
          f"cases={len(expected)} accepted={expected.count(b'1')} "
          f"denied={expected.count(b'0')}")


if __name__ == "__main__":
    main()
