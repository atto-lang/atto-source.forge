; Arithmetic model only: not a proof of frame placement, ownership, or guest cleanup.
(set-logic QF_BV)
(define-fun zero () (_ BitVec 64) #x0000000000000000)
(define-fun one () (_ BitVec 64) #x0000000000000001)
(define-fun width () (_ BitVec 64) #x0000000000000040)
(define-fun prefix ((n (_ BitVec 64))) (_ BitVec 64)
  (ite (= n width) #xffffffffffffffff (bvsub (bvshl one n) one)))
(define-fun valid ((cap (_ BitVec 64)) (m (_ BitVec 64))) Bool
  (and (bvule cap width) (= (bvand m (bvnot (prefix cap))) zero)
       (= (bvand m (bvadd m one)) zero)))
(define-fun oracle ((cap (_ BitVec 64)) (m (_ BitVec 64))) Bool
  (and (bvule cap width) (= (bvlshr m cap) zero)
       (= (bvand (bvlshr m one) (bvnot m)) zero)))
(declare-fun cap () (_ BitVec 64))
(declare-fun m () (_ BitVec 64))
(declare-fun k () (_ BitVec 64))
; All masks and capacities: independent adjacent-bit characterization.
(push) (assert (distinct (valid cap m) (oracle cap m))) (check-sat) (pop)
; Every representable prefix up to capacity is valid.
(push) (assert (bvule k cap)) (assert (bvule cap width))
(assert (not (valid cap (prefix k)))) (check-sat) (pop)
; Append the next ordinal without a hole or capacity escape.
(push) (assert (bvult k cap)) (assert (bvule cap width))
(assert (or (not (= (bvor (prefix k) (bvshl one k)) (prefix (bvadd k one))))
            (not (valid cap (prefix (bvadd k one)))))) (check-sat) (pop)
; Dropping the highest initialized ordinal gives the previous valid prefix.
(push) (assert (bvult zero k)) (assert (bvule k cap)) (assert (bvule cap width))
(assert (or (not (= (bvand (prefix k) (bvnot (bvshl one (bvsub k one))))
                    (prefix (bvsub k one))))
            (not (valid cap (prefix (bvsub k one)))))) (check-sat) (pop)
; Nonvacuity: full-width prefix and a rejected hole.
(push) (assert (= cap width)) (assert (= m #xffffffffffffffff))
(assert (valid cap m)) (check-sat) (pop)
(push) (assert (= cap width)) (assert (= m #x0000000000000005))
(assert (not (valid cap m))) (check-sat) (pop)
