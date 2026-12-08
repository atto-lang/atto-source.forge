; Unsigned 64-bit host budget arithmetic. This does not prove actual native stack use.
(set-logic QF_BV)
(declare-const e (_ BitVec 64))
(declare-const b (_ BitVec 64))
(declare-const r (_ BitVec 64))
(declare-const b2 (_ BitVec 64))
(declare-const r2 (_ BitVec 64))
(define-fun fits ((x (_ BitVec 64)) (y (_ BitVec 64)) (z (_ BitVec 64))) Bool
  (and (bvule z y) (bvule x (bvsub y z))))
(define-fun oracle () Bool
  (bvule (bvadd ((_ zero_extend 1) e) ((_ zero_extend 1) r)) ((_ zero_extend 1) b)))
; Equivalence to nonwrapping arithmetic.
(push)
(assert (not (= (fits e b r) oracle)))
(check-sat)
(pop)
; A larger budget cannot turn an admitted estimate into a denial.
(push)
(assert (and (fits e b r) (bvule b b2) (not (fits e b2 r))))
(check-sat)
(pop)
; Reducing a reserve cannot turn an admission into a denial.
(push)
(assert (and (fits e b r) (bvule r2 r) (not (fits e b r2))))
(check-sat)
(pop)
; Wrapped addition gives a wrong admission.
(push)
(assert (and (bvule (bvadd e r) b) (not oracle)))
(check-sat)
(pop)
; Ignoring the reserve gives a wrong admission.
(push)
(assert (and (bvule e b) (not oracle)))
(check-sat)
(pop)
