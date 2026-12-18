; Abstract two-version guarded scalar SSA, not compiler refinement.
(set-logic ALL)
(declare-datatypes () ((Outcome (Value (payload Int)) Overflow DivideFault)))
(declare-const old Outcome)
(declare-const rhs Outcome)
(declare-const next Outcome)
(declare-const g Bool)
(declare-const h Bool)
; Imperative update only evaluates the selected right-hand side.
(define-fun step ((prior Outcome) (guard Bool) (value Outcome)) Outcome
  (ite ((_ is Value) prior) (ite guard value prior) prior))
; Normal-flow join, preceded by successful initializer evaluation.
(define-fun join-version ((prior Outcome) (guard Bool) (value Outcome)) Outcome
  (ite ((_ is Value) prior) (ite guard value prior) prior))
(define-fun v1 () Outcome (join-version old g rhs))
(define-fun v2 () Outcome (join-version v1 h next))
(push) (assert (distinct v2 (step (step old g rhs) h next))) (check-sat) (pop)
(push) (assert ((_ is Value) old)) (assert (not g)) (assert (distinct v1 old)) (check-sat) (pop)
(push) (assert ((_ is Value) old)) (assert g) (assert (distinct v1 rhs)) (check-sat) (pop)
(push) (assert (not ((_ is Value) old))) (assert (distinct v2 old)) (check-sat) (pop)
(push) (assert (not ((_ is Value) v1))) (assert (distinct v2 v1)) (check-sat) (pop)
; Witnesses for stale version, eager RHS, and erased initializer fault.
(push) (assert (= old (Value 1))) (assert (= rhs (Value 2))) (assert g) (assert (not h)) (assert (distinct v2 old)) (check-sat) (pop)
(push) (assert (= old (Value 42))) (assert (= rhs DivideFault)) (assert (not g)) (assert (distinct v1 rhs)) (check-sat) (pop)
(push) (assert (= old Overflow)) (assert (= rhs (Value 42))) (assert g) (assert (distinct v1 rhs)) (check-sat) (pop)
