#!/usr/bin/env python3
"""Exhaustively unroll an independent finite pattern semantics into QF_BV.
Proof domain: exactly four atoms, input length 0..6, binary elements,
wildcard, rest, literal zero and literal one. No adjacent rest.
This is a model proof, not a verified C++ translation.
"""
from itertools import product
import subprocess

M, N = 4, 6
s = ["(set-logic QF_BV)", "(declare-const n (_ BitVec 3))",
     "(assert (bvule n #b110))"]
def bv(k):
    return f"#b{k:03b}"
def AND(*a):
    return "(and " + " ".join(a) + ")" if len(a)>1 else (a[0] if a else "true")
def OR(*a):
    return "(or " + " ".join(a) + ")" if len(a)>1 else (a[0] if a else "false")
def NOT(a):
    return f"(not {a})"
def EQ(a,b):
    return f"(= {a} {b})"
def rest(i):
    return EQ(f"p{i}", "#b01")
def atom(i,j):
    return OR(EQ(f"p{i}","#b00"),AND(EQ(f"p{i}","#b10"),NOT(f"x{j}")),
              AND(EQ(f"p{i}","#b11"),f"x{j}"))
for i in range(M):
    s.append(f"(declare-const p{i} (_ BitVec 2))")
for j in range(N):
    s.append(f"(declare-const x{j} Bool)")
for i in range(M-1):
    s.append("(assert "+NOT(AND(rest(i),rest(i+1)))+")")
for j in range(N+1):
    s.append(f"(define-fun d{M}_{j} () Bool {EQ('n',bv(j))})")
# Suffix DP. Descending j is essential for the rest-consumes-one branch.
for i in range(M-1,-1,-1):
    for j in range(N,-1,-1):
        take = f"(bvult {bv(j)} n)"
        skip = f"d{i+1}_{j}"
        consume = AND(take,f"d{i}_{j+1}") if j<N else "false"
        fixed = AND(take,atom(i,j),f"d{i+1}_{j+1}") if j<N else "false"
        s.append(f"(define-fun d{i}_{j} () Bool (ite {rest(i)} {OR(skip,consume)} {fixed}))")
# Independent enumeration of all complete segment lengths. Unlike the
# recurrence above this uses no suffix states and no recursive calls.
terms=[]
for lens in product(range(N+1),repeat=M):
    total=sum(lens)
    if total>N:
        continue
    checks=[EQ("n",bv(total))]
    offset=0
    for i,length in enumerate(lens):
        if length==1:
            checks.append(OR(rest(i),atom(i,offset)))
        else:
            checks.append(rest(i))
        offset+=length
    terms.append(AND(*checks))
s.append("(define-fun enumerated () Bool "+OR(*terms)+")")
s += ["(push)", "(assert (xor d0_0 enumerated))", "(check-sat)", "(pop)",
      # A nonempty match with a rest consuming more than one element exists.
      "(push)", "(assert (= n #b110))", "(assert d0_0)", "(check-sat)", "(pop)",
      # A complete rejection is reachable (not a universally true DP).
      "(push)", "(assert (= n #b000))", "(assert (not d0_0))", "(check-sat)", "(pop)"]
result=subprocess.run(["z3","-in"],input="\n".join(s)+"\n",text=True,capture_output=True,timeout=60)
if result.returncode!=0 or result.stderr or result.stdout.split()!=["unsat","sat","sat"]:
    raise SystemExit(f"unexpected solver result: {result.returncode} {result.stdout} {result.stderr}")
print(result.stdout,end="")
print(f"PATTERN_SMT_PASS partitions={len(terms)}")
