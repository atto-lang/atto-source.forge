; Local inductive upper-bound obligations for max-path recurrence.
; Integer abstraction: actual host estimator and bounded paths tested separately.
(set-logic QF_LIA)
(declare-const own Int)
(declare-const outA Int)
(declare-const outB Int)
(declare-const a Int)
(declare-const b Int)
(declare-const nextA Int)
(declare-const nextB Int)
(define-fun mx ((x Int) (y Int)) Int (ite (>= x y) x y))
(assert (and (> own 0) (>= outA 0) (>= outB 0) (>= a 0) (>= b 0)))
(define-fun total () Int (+ own (mx (+ outA a) (+ outB b))))
; Either child path and a leaf path are dominated by the recurrence.
(push) (assert (< total (+ own outA a))) (check-sat) (pop)
(push) (assert (< total (+ own outB b))) (check-sat) (pop)
(push) (assert (< total own)) (check-sat) (pop)
; Monotonicity of the recurrence in child estimates.
(push) (assert (and (>= nextA a) (>= nextB b)))
(assert (< (+ own (mx (+ outA nextA) (+ outB nextB))) total)) (check-sat) (pop)
; A uniform maximum charge bounds the next frame when children fit prior bound.
(declare-const prior Int)
(declare-const charge Int)
(push) (assert (and (<= a prior) (<= b prior) (<= (+ own outA) charge) (<= (+ own outB) charge)))
(assert (> total (+ prior charge))) (check-sat) (pop)
; Omitted outgoing area can undercount.
(push) (assert (< (+ own (mx a b)) total)) (check-sat) (pop)
; Exact-fit case is possible.
(push) (assert (= (+ own outA a) total)) (check-sat) (pop)
