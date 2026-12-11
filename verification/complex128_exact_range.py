#!/usr/bin/env python3
"""Bitvector abstraction of the binary64 exact integer interval.

Models normalized significands, not actual compiler floating-point conversion.
"""
print('''(set-logic QF_BV)
(declare-const x (_ BitVec 64))
(declare-const r (_ BitVec 64))
(declare-const i (_ BitVec 64))
(define-fun sign () (_ BitVec 64) #x8000000000000000)
(define-fun cap () (_ BitVec 64) #x0020000000000000)
(define-fun mag () (_ BitVec 64) (ite (bvslt x (_ bv0 64)) (bvneg x) x))
(define-fun accepted () Bool (and (bvsge x #xffe0000000000000) (bvsle x cap)))
(echo "magnitude-guard")
(push)(assert (distinct accepted (bvule mag cap)))(check-sat)(pop)
(echo "conjugation-involution")
(push)(assert (distinct (concat r (bvxor (bvxor i sign) sign)) (concat r i)))(check-sat)(pop)
(echo "conjugation-preserves-payload")
(push)(assert (distinct (bvand (bvxor i sign) #x7fffffffffffffff) (bvand i #x7fffffffffffffff)))(check-sat)(pop)''')
for k in range(53):
    lo, hi, shift = 1 << k, 1 << (k + 1), 52 - k
    print(f'''(echo "normalized-{k}")
(push)
(assert accepted)
(assert (and (bvuge mag (_ bv{lo} 64)) (bvult mag (_ bv{hi} 64))))
(define-fun sig () (_ BitVec 64) (bvshl mag (_ bv{shift} 64)))
(assert (or (bvult sig (_ bv4503599627370496 64)) (bvuge sig cap)
  (distinct (bvlshr sig (_ bv{shift} 64)) mag)))
(check-sat)(pop)''')
print('''(echo "upper-endpoint")
(push)(assert accepted)(assert (= mag cap))
(assert (distinct (bvshl (_ bv4503599627370496 64) (_ bv1 64)) mag))(check-sat)(pop)
(echo "positive-endpoint-witness")
(push)(assert accepted)(assert (= x cap))(check-sat)(pop)
(echo "negative-endpoint-witness")
(push)(assert accepted)(assert (= x (bvneg cap)))(check-sat)(pop)''')
