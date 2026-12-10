; 64-bit unsigned implementation arithmetic, with independent 66-bit cost.
; Valid canonical logical keys have quote_count <= raw byte length.
(set-logic QF_BV)
(declare-const cap (_ BitVec 64))
(declare-const raw (_ BitVec 64))
(declare-const quotes (_ BitVec 64))
(define-fun three () (_ BitVec 64) (_ bv3 64))
(define-fun admit () Bool
  (and (bvuge cap three)
       (bvule raw (bvsub cap three))
       (bvule quotes (bvsub (bvsub cap three) raw))))
(define-fun wide-cost () (_ BitVec 66)
  (bvadd (bvadd ((_ zero_extend 2) raw) ((_ zero_extend 2) quotes)) (_ bv3 66)))
(assert (bvule quotes raw))
; Equivalent to mathematical cost comparison for all 64-bit inputs.
(push) (assert (distinct admit (bvule wide-cost ((_ zero_extend 2) cap)))) (check-sat) (pop)
; Both guarded subtractions are non-wrapping when admitted.
(push) (assert admit) (assert (or (bvugt (bvsub cap three) cap) (bvugt (bvsub (bvsub cap three) raw) (bvsub cap three)))) (check-sat) (pop)
; Accepted sums fit in machine width.
(push) (assert admit) (assert (bvugt wide-cost ((_ zero_extend 2) #xffffffffffffffff))) (check-sat) (pop)
; Negative control: naive sum wraps and falsely admits.
(push) (assert (not admit)) (assert (bvule (bvadd (bvadd raw quotes) three) cap)) (check-sat) (pop)
; Negative control: missing newline can falsely admit.
(push) (assert (not admit)) (assert (bvule (bvsub wide-cost (_ bv1 66)) ((_ zero_extend 2) cap))) (check-sat) (pop)
