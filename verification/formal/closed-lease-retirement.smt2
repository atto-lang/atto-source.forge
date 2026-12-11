; MODEL ONLY: closed continuation fence with physical execution debt.
; Assumes serialized, authenticated lease settlement and irreversible close.
; No claim of real worker termination, implementation refinement or fairness.
(set-logic QF_LIA)
(declare-const capacity Int)
(declare-const debt Int)
(declare-const op Int)
(declare-const valid Bool)
(assert (and (> capacity 0) (<= 0 debt) (<= debt capacity) (<= 0 op) (<= op 6)))
; Operations: register, claim, retain, release, cancel, advance, close.
; At closed state only a valid release with positive debt changes accounting.
(define-fun release () Bool (and (= op 3) valid (> debt 0)))
(define-fun next () Int (ite release (- debt 1) debt))
(define-fun ready () Bool (= debt 0))
; 1: closed debt remains in range.
(push)(assert (or (< next 0) (> next capacity)))(check-sat)(pop)
; 2: retirement readiness is absorbing.
(push)(assert ready)(assert (not (= next 0)))(check-sat)(pop)
; 3: a valid release strictly decreases positive debt.
(push)(assert release)(assert (>= next debt))(check-sat)(pop)
; 4: all denied operations preserve debt.
(push)(assert (not release))(assert (distinct next debt))(check-sat)(pop)
; 5: invalid release never clears a positive debt.
(push)(assert (and (= op 3) (not valid) (> debt 0)))(assert (= next 0))(check-sat)(pop)
; 6: a final valid release reaches readiness.
(push)(assert (and release (= debt 1) (= next 0)))(check-sat)(pop)
; 7: a noncooperative release can stall indefinitely.
(push)(assert (and (= op 3) (not valid) (> debt 0) (= next debt)))(check-sat)(pop)
; 8: weakened readiness (ignores physical debt) is unsound.
(push)(assert (> debt 0))(check-sat)(pop)
; 9: mutant allowing retain after close escapes readiness.
(push)(assert (and ready (= op 2) (> (+ next 1) 0)))(check-sat)(pop)
; 10: mutant accepting invalid release destroys outstanding debt.
(push)(assert (and (= op 3) (not valid) (= debt 1) (= (- debt 1) 0)))(check-sat)(pop)
