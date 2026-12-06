#!/usr/bin/env python3
"""Strict solver replay and deliberate changes to the abstract transition."""
from pathlib import Path
import subprocess

model = Path(__file__).resolve().parents[1] / "formal/MultiPoolReceiptGenerationBitvectors.smt2"
source = model.read_text()
expected = ["unsat"] * 10 + ["sat"] * 6

def require(ok, detail):
    if not ok:
        raise RuntimeError(detail)

def solve(text):
    p = subprocess.run(["z3", "-in", "-smt2"], input=text, text=True,
                       capture_output=True, timeout=60)
    require(p.returncode == 0 and not p.stderr, p.stderr)
    answers = p.stdout.splitlines()
    require(len(answers) == 16 and all(x in ("sat", "unsat") for x in answers), str(answers))
    return answers

require(solve(source) == expected, "baseline transcript mismatch")
for name, before, after, query in [
    ("omit_generation_check", "(and a owner (= token g))", "(and a owner)", 6),
    ("omit_owner_check", "(and a owner (= token g))", "(and a (= token g))", 10),
    ("allow_reserve_at_max", "(and (not a) (distinct g maxgen))", "(not a)", 2),
    ("increment_by_zero", "(bvadd g (_ bv1 64))", "g", 4),
]:
    require(source.count(before) == 1, "mutation target: " + name)
    require(solve(source.replace(before, after))[query-1] == "sat", "undetected mutant: " + name)
    print("GENERATION_MUTATION_DETECTED", name)
print("GENERATION_MUTATION_PASS 10 UNSAT 6 SAT 4 MUTANTS ABSTRACT_ONLY")
