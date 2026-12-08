; Abstract recurrence bound for Forge's native scalar call-graph analysis.
; Proves arithmetic steps, not refinement of emitted assembly or OS stack use.
(set-logic QF_LIA)
(declare-const d Int)
(declare-const f Int)
(declare-const a Int)
(declare-const p Int)
(define-fun upper ((depth Int)) Int (+ 8 (* 2176 depth)))
; Base case: a depth-denied call has pushed its return address only.
(push)
(assert (not (= (upper 0) 8)))
(check-sat)
(pop)
; Inductive step for a call edge (including a final depth-denied call).
(push)
(assert (and (<= 0 d) (< d 128) (<= 96 f) (<= f 2144)
             (<= 0 a) (<= a 32) (<= 0 p) (<= p (upper d))
             (> (+ f a p) (upper (+ d 1)))))
(check-sat)
(pop)
; A leaf uses no outgoing call area.
(push)
(assert (and (<= 0 d) (< d 128) (<= 96 f) (<= f 2144)
             (> f (upper (+ d 1)))))
(check-sat)
(pop)
; Wrapper and maximum depth preserve the finite numerical bound.
(push)
(assert (and (<= 0 d) (<= d 128) (> (+ 32 (upper d)) 278568)))
(check-sat)
(pop)
; A mutant dropping the final denied-call contribution is not an upper bound.
(push)
(assert (and (= d 0) (= f 2144) (= a 32) (= p 8)
             (> (+ f a p) (* 2176 (+ d 1)))))
(check-sat)
(pop)
; Full independent envelope can exceed a 256 KiB stack budget.
(push)
(assert (and (= d 128) (> (+ 32 (upper d)) 262144)))
(check-sat)
(pop)
