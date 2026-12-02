; Abstract generated-frame budget accounting, not a production stack bound.
; The 16 KiB reserve is an illustrative policy parameter, not measured host use.
(set-logic QF_LIA)
(declare-const n Int)
(declare-const argc Int)
(declare-const used Int)
(declare-const reserve Int)
(declare-const depth Int)
(define-fun total () Int 262144)
(define-fun frame () Int (* 16 (div (+ (* 8 (+ 9 n)) 15) 16)))
(define-fun outgoing () Int (* 16 (div (+ (* 8 (ite (> argc 4) (- argc 4) 0)) 15) 16)))
(define-fun charge () Int (+ frame outgoing 16))
(define-fun domain () Bool (and (<= 1 n) (<= n 256) (<= 0 argc) (<= argc 8) (<= 0 reserve) (<= reserve total) (<= 0 used) (<= used (- total reserve))))
(define-fun remaining () Int (- total reserve used))
(define-fun admit () Bool (<= charge remaining))
; Each frame charge is positive and bounded by the independent maximum.
(push) (assert domain) (assert (not (and (> charge 0) (<= charge 2176)))) (check-sat) (pop)
; A subtraction-based admission check preserves budget without overflow.
(push) (assert domain) (assert admit) (assert (not (and (<= 0 (+ used charge)) (<= (+ used charge) (- total reserve))))) (check-sat) (pop)
; Rejection is equivalent to the proposed frame exceeding available budget.
(push) (assert domain) (assert (distinct (not admit) (> (+ used charge reserve) total))) (check-sat) (pop)
; Paired release restores the exact pre-admission charge.
(push) (assert domain) (assert admit) (assert (distinct (- (+ used charge) charge) used)) (check-sat) (pop)
; A conservative uniform 112-frame envelope fits with illustrative 16 KiB reserve.
(push) (assert (<= 0 depth)) (assert (<= depth 112)) (assert (> (+ (* depth 2176) 16384) total)) (check-sat) (pop)
; Nonvacuity: 113 maximal envelope charges no longer fit that reserve.
(push) (assert (= depth 113)) (assert (> (+ (* depth 2176) 16384) total)) (check-sat) (pop)
; Nonvacuity: exact fit can be admitted.
(push) (assert domain) (assert admit) (assert (= charge remaining)) (check-sat) (pop)
; Mutation: checking only the old budget can admit a new charge past the limit.
(push) (assert domain) (assert (= remaining 0)) (assert (> (+ used charge reserve) total)) (check-sat) (pop)
