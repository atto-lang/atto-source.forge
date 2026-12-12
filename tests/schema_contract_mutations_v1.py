"""Negative controls for the restricted host contract checker, not guest evidence."""
import pathlib
import resource
import subprocess
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
HEADER = ROOT / "include/atto/schema_scalar_contract_v1.hpp"
MUTANTS = {
    "omit_presence": (" || (r.required && !w.required)", ""),
    "omit_nullability": (" || (!r.nullable && w.nullable)", ""),
    "omit_type": (" || w.type!=r.type", ""),
    "omit_range": ("return b.min>=r.range->min && b.max<=r.range->max;", "(void)b; return true;"),
}


def main():
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    original = HEADER.read_text(encoding="utf-8")
    for name, (old, new) in MUTANTS.items():
        if original.count(old) != 1:
            raise RuntimeError(f"{name}: missing or ambiguous mutation anchor")
        test = "schema_scalar_product_v1.cpp" if name == "omit_type" else "schema_scalar_contract_v1.cpp"
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            (root / "atto").mkdir()
            (root / "atto/schema_scalar_contract_v1.hpp").write_text(original.replace(old, new), encoding="utf-8")
            exe = root / "mutant"
            subprocess.run(["g++", "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", "-pedantic",
                            "-I" + directory, str(ROOT / "tests" / test), "-o", str(exe)], check=True, timeout=60)
            result = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            if result.returncode == 0 or "mismatch" not in result.stderr:
                raise RuntimeError(f"{name}: expected oracle mismatch; got {result.returncode}: {result.stderr}")
            print(f"{name}: detected by {test}")


if __name__ == "__main__":
    main()
