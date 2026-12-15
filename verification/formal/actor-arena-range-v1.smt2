; 64-bit integer range guard, assuming valid host spans and nonempty owner.
; 65-bit endpoint arithmetic is an independent, nonwrapping specification.
(set-logic QF_BV)
(declare-const s (_ BitVec 64))
(declare-const n (_ BitVec 64))
(declare-const o (_ BitVec 64))
(declare-const m (_ BitVec 64))
(define-fun zero () (_ BitVec 64) (_ bv0 64))
(define-fun max () (_ BitVec 64) #xffffffffffffffff)
(define-fun se () (_ BitVec 65) (bvadd ((_ zero_extend 1) s) ((_ zero_extend 1) n)))
(define-fun oe () (_ BitVec 65) (bvadd ((_ zero_extend 1) o) ((_ zero_extend 1) m)))
(define-fun bound () (_ BitVec 65) ((_ zero_extend 1) max))
(define-fun valid () Bool (and (distinct s zero) (distinct o zero) (distinct m zero)
  (bvule se bound) (bvule oe bound)))
(define-fun disjoint () Bool (or (bvuge ((_ zero_extend 1) s) oe) (bvuge ((_ zero_extend 1) o) se)))
(define-fun spec () Bool (or (= n zero) (and valid disjoint)))
(define-fun guard () Bool (or (= n zero)
  (and (distinct s zero) (distinct o zero) (distinct m zero)
       (bvule n (bvsub max s)) (bvule m (bvsub max o))
       (or (bvuge s (bvadd o m)) (bvuge o (bvadd s n))))))
; equivalence, no overflow or overlap on nonempty accepted spans.
(push) (assert (distinct guard spec)) (check-sat) (pop)
(push) (assert (and guard (distinct n zero) (not valid))) (check-sat) (pop)
(push) (assert (and guard (distinct n zero) (not disjoint))) (check-sat) (pop)
; boundary contact is disjoint when all endpoints are valid.
(push) (assert (and valid (distinct n zero) (= se ((_ zero_extend 1) o)) (not guard))) (check-sat) (pop)
; Mutant: permit wrapped endpoints.
(push) (assert (and (distinct n zero) (distinct s zero) (distinct o zero) (distinct m zero)
  (or (bvuge s (bvadd o m)) (bvuge o (bvadd s n))) (not spec))) (check-sat) (pop)
; Mutant: permit intersecting intervals.
(push) (assert (and valid (distinct n zero) (not disjoint))) (check-sat) (pop)
