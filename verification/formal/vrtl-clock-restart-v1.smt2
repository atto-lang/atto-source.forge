; Abstract scalar clock and fixed-window restart policy, signed-i64 domain.
; Mathematical integers; no scheduler persistence, concurrency or compiler refinement.
(set-logic QF_LIA)
(declare-const now Int)
(declare-const start Int)
(declare-const last Int)
(declare-const window Int)
(declare-const used Int)
(declare-const limit Int)
(define-fun max64 () Int 9223372036854775807)
(define-fun valid () Bool (and (<= 1 limit) (<= limit 4294967295) (<= 1 window) (<= window max64) (<= 0 start) (<= start last) (<= last max64) (<= 0 used) (<= used limit) (<= 0 now) (<= now max64)))
(define-fun forward () Bool (and valid (>= now last)))
(define-fun reset () Bool (>= (- now start) window))
(define-fun next-used () Int (ite reset 1 (ite (= used limit) (- 3) (+ used 1))))
; Forward time makes subtraction representable.
(push) (assert forward) (assert (not (and (<= 0 (- now start)) (<= (- now start) max64)))) (check-sat) (pop)
; A successful result always fits the configured budget.
(push) (assert forward) (assert (>= next-used 0)) (assert (not (and (<= 1 next-used) (<= next-used limit)))) (check-sat) (pop)
; Exact boundary resets even when prior window exhausted.
(push) (assert forward) (assert (= (- now start) window)) (assert (distinct next-used 1)) (check-sat) (pop)
; No reset at one tick before boundary.
(push) (assert forward) (assert (= (- now start) (- window 1))) (assert (distinct next-used (ite (= used limit) (- 3) (+ used 1)))) (check-sat) (pop)
; Exhaustion inside the current window cannot admit more work.
(push) (assert forward) (assert (not reset)) (assert (= used limit)) (assert (distinct next-used (- 3))) (check-sat) (pop)
; Monotonic advance with nonnegative now preserves signed-i64 domain.
(declare-const next Int)
(push) (assert (<= 0 now)) (assert (<= now next)) (assert (<= next max64)) (assert (not (and (<= 0 next) (<= next max64) (<= now next)))) (check-sat) (pop)
; Nonvacuity: exact reset, exhaustion, and final valid increment.
(push) (assert forward) (assert (= (- now start) window)) (assert (= used limit)) (check-sat) (pop)
(push) (assert forward) (assert (not reset)) (assert (= used limit)) (check-sat) (pop)
(push) (assert forward) (assert (not reset)) (assert (= used (- limit 1))) (assert (= next-used limit)) (check-sat) (pop)
; Mutant: a strict > boundary condition differs at equality.
(push) (assert forward) (assert (= (- now start) window)) (assert (= used limit)) (assert (distinct next-used (- 3))) (check-sat) (pop)
