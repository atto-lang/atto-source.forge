"""Pure adapter finite refinement plus optional real compiler qualification."""
import argparse
import itertools
import json
from pathlib import Path
import subprocess
import tempfile

from index_declarations_adapter_v1 import facts, run, unit_ok

CHAIN = b"fnc increment(int input): int { return input + 1; }\nfnc twice(int input): int { return input + input; }\nfnc main(): int { return twice(increment(10)); }\n"
ROWS = b"F\tincrement\t1\tint\nP\tinput\nF\ttwice\t1\tint\nP\tinput\nF\tmain\t0\tint\n"
DIGEST = "0f1e58f6498709a43f27e086211ab9cf9290ea8b01ec2c7678326669c1472ea6"


def projection(output):
    rows = [json.loads(row) for row in output.splitlines()]
    assert rows[0]["source_sha256"] == DIGEST
    assert rows[0]["unit"] == "src/scalar_chain.atto"
    assert all(r["coverage"] == "partial" for r in rows if r["kind"] == "function")
    return [r["id"] for r in rows[1:]]


def model():
    assert projection(facts(CHAIN, "src/scalar_chain.atto", ROWS)) == [
        "increment/1", "increment/1#input@0", "twice/1", "twice/1#input@0", "main/0"]
    checked = 0
    # Independent Python strict UTF-8 decoder/category oracle.
    import unicodedata
    def oracle(unit):
        try:
            unit.encode("utf-8", "strict")
        except UnicodeError:
            return False
        return (all(part not in ("", ".", "..") for part in unit.split("/"))
                and all(unicodedata.category(c) != "Cc" and c not in ":\\"
                        for c in unit))
    def compare(unit):
        if unit_ok(unit) != oracle(unit):
            raise RuntimeError(("logical identity mismatch", repr(unit)))
    for cp in range(0x110000):
        compare("src/" + chr(cp) + ".atto")
        checked += 1
    alphabet = "a1./-_:\\\n"
    for n in range(5):
        for prefix in itertools.product(alphabet, repeat=n):
            compare("".join(prefix))
            checked += 1
    for unit in ["main.ores","logical","src/日本😀",'src/a"b',"src/a b","é"*510+".atto","x"*4096]:
        compare(unit)
        if not unit_ok(unit):
            raise RuntimeError(("valid key rejected", unit))
        checked += 1
    # Construct complete synthetic native row inventories, varying all of
    # arity declaration, actual count, uniqueness, type, root, framing and order.
    streams = 0
    admitted = 0
    for arity, actual, duplicate, typ, root, framed, swapped in itertools.product(
            range(4), range(4), (False, True), ("int", "bool", "void"),
            (False, True), (False, True), (False, True)):
        params = ["x" if duplicate else f"x{i}" for i in range(actual)]
        block = f"F\tf\t{arity}\t{typ}\n" + "".join(f"P\t{p}\n" for p in params)
        main = "F\tmain\t0\tint\n" if root else ""
        rows = (main + block if swapped else block + main).encode()
        if not framed:
            rows = rows[:-1]
        expected = root and framed and arity == actual and typ != "void" and (not duplicate or actual <= 1)
        try:
            data = facts(CHAIN, "src/scalar_chain.atto", rows)
        except ValueError:
            assert not expected, rows
        else:
            assert expected, rows
            records = [json.loads(row) for row in data.splitlines()]
            assert len(records) == 3 + actual
            ids = [r["id"] for r in records[1:]]
            assert len(ids) == len(set(ids))
            bindings = [r for r in records if r["kind"] == "binding"]
            assert [r["param_index"] for r in bindings] == list(range(actual))
            assert all(r["fn"] == f"f/{arity}" for r in bindings)
            admitted += 1
        streams += 1
    print(f"adapter refinement: {checked} paths, {streams} row inventories, {admitted} admitted")


def declarations_only(rows):
    # The independent legacy row adapter deliberately exports declarations
    # only. Do not disguise missing bodies as full semantic equivalence.
    result=[]
    for row in rows:
        if row["kind"] not in ("unit","function","binding"):
            continue
        r=dict(row)
        if r["kind"]=="unit":
            r.pop("compiler_version")
        if r["kind"]=="function":
            assert r["coverage"]=="partial"
            r.pop("gaps")
        result.append(r)
    return result


def compiler_test(compiler):
    with tempfile.TemporaryDirectory() as d:
        src = Path(d) / "main.atto"
        src.write_bytes(CHAIN)
        command = [str(compiler.resolve()), "emit-call-asm", "x86_64", str(src)]
        before = subprocess.check_output(command, timeout=30)
        assert before
        output = run(compiler, src, "src/scalar_chain.atto")
        assert projection(output) == projection(facts(CHAIN, "src/scalar_chain.atto", ROWS))
        assert run(compiler, src, "src/scalar_chain.atto") == output
        native=subprocess.check_output([str(compiler.resolve()),"--index-facts-v1",str(src),"src/scalar_chain.atto"],timeout=30).decode()
        assert declarations_only([json.loads(x) for x in native.splitlines()]) == declarations_only([json.loads(x) for x in output.splitlines()])
        for unit in ["logical", "main.ores", "src/日本😀", 'src/a"b', "src/a b", "x"*4096]:
            via_adapter=run(compiler, src, unit)
            via_native=subprocess.check_output([str(compiler.resolve()),"--index-facts-v1",str(src),unit],timeout=30).decode()
            a=[json.loads(x) for x in via_adapter.splitlines()]
            b=[json.loads(x) for x in via_native.splitlines()]
            if declarations_only(a) != declarations_only(b) or a[0]["unit"] != unit:
                raise RuntimeError(("native/adapter mismatch", unit))
        assert subprocess.check_output(command, timeout=30) == before
        # A checked bool formal must not be reported as an int by either route.
        for bad in (b"fnc flag(bool x):bool{return x;} fnc main():int{return 0;}",
                    b"fnc main():int{return missing();}",
                    b"use namespace demo; fnc main():int{return 0;}"):
            src.write_bytes(bad)
            for args in (("--index-facts-v1",str(src),"main.atto"),("index-declaration-rows-v1",str(src))):
                rejected=subprocess.run([str(compiler.resolve()),*args],capture_output=True,timeout=30)
                if rejected.returncode==0 or rejected.stdout:
                    raise AssertionError(("unsupported declaration published",args,bad,rejected.stdout))
            try:
                run(compiler, src, "main.atto")
            except (ValueError, subprocess.CalledProcessError):
                pass
            else:
                raise AssertionError("invalid compiler source admitted")
    print("real Forge compiler declaration projection and assembly stability: PASS")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--compiler", type=Path)
    args = parser.parse_args()
    model()
    if args.compiler:
        compiler_test(args.compiler)
