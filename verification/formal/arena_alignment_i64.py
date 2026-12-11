#!/usr/bin/env python3
"""Generate finite-width alignment refinement obligations for all legal i64 alignments."""
print('''; Forge/LLVM division remainder versus Rust low-bit remainder.
(set-logic QF_BV)
(declare-const c (_ BitVec 64))
(assert (bvsge c (_ bv0 64)))''')
for k in range(63):
    a = 1 << k
    print(f'''(echo "alignment-{k}")
(push)
(define-fun a () (_ BitVec 64) (_ bv{a} 64))
(define-fun product () (_ BitVec 64) (bvmul (bvudiv c a) a))
(define-fun remainder () (_ BitVec 64) (bvsub c product))
(define-fun mask_remainder () (_ BitVec 64) (bvand c (bvsub a (_ bv1 64))))
(define-fun padding () (_ BitVec 64) (ite (= remainder (_ bv0 64)) (_ bv0 64) (bvsub a remainder)))
(assert (or (bvugt product c) (bvuge remainder a)
  (distinct remainder mask_remainder) (bvuge padding a)
  (distinct (bvurem (bvadd ((_ zero_extend 1) c) ((_ zero_extend 1) padding)) ((_ zero_extend 1) a)) (_ bv0 65))))
(check-sat)
(pop)''')
print('''(echo "max-alignment-witness")
(push)(assert (= c (_ bv9223372036854775807 64)))
(assert (= (bvand c (_ bv4611686018427387903 64)) (_ bv4611686018427387903 64)))
(check-sat)(pop)''')
