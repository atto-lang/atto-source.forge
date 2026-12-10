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
; Exact allocator arithmetic used by emit_function and emit_node.
(define-fun frame-raw () Int (* 8 (+ 9 n)))
(define-fun outgoing-raw () Int (* 8 (ite (> argc 4) (- argc 4) 0)))
; Each allocation is aligned, fits the raw slots, and is minimal among
; nonnegative aligned sizes. A smaller aligned size would be <= size-16.
(push) (assert domain) (assert (not (and (= (mod frame 16) 0) (<= frame-raw frame) (< (- frame 16) frame-raw)))) (check-sat) (pop)
(push) (assert domain) (assert (not (and (= (mod outgoing 16) 0) (<= outgoing-raw outgoing) (< (- outgoing 16) outgoing-raw)))) (check-sat) (pop)
; No outgoing area for register-only calls; stack arguments always fit.
(push) (assert domain) (assert (distinct (= outgoing 0) (<= argc 4))) (check-sat) (pop)
; Frame plus outgoing area and the two eight-byte words preserve alignment.
(push) (assert domain) (assert (distinct (mod charge 16) 0)) (check-sat) (pop)
; Controls: raw allocation without rounding can break alignment; omitting
; outgoing space can undercount an otherwise admissible frame charge.
(push) (assert domain) (assert (distinct (mod frame-raw 16) 0)) (check-sat) (pop)
(push) (assert domain) (assert (<= (+ frame 16) remaining)) (assert (> charge remaining)) (check-sat) (pop)
; Extended arithmetic profile for matcher frames: at most 512 nodes.
; This remains per-frame accounting, excludes additional entry wrappers and
; does not certify a real actor stack, graph depth, or host reserve.
(define-fun matcher-domain () Bool (and (<= 1 n) (<= n 512) (<= 0 argc) (<= argc 8) (<= 0 reserve) (<= reserve total) (<= 0 used) (<= used (- total reserve))))
(push) (assert matcher-domain) (assert (not (and (> charge 0) (<= charge 4224)))) (check-sat) (pop)
(push) (assert matcher-domain) (assert admit) (assert (not (and (<= 0 (+ used charge)) (<= (+ used charge) (- total reserve))))) (check-sat) (pop)
(push) (assert matcher-domain) (assert admit) (assert (distinct (- (+ used charge) charge) used)) (check-sat) (pop)
(push) (assert matcher-domain) (assert (not (and (= (mod frame 16) 0) (<= frame-raw frame) (< (- frame 16) frame-raw)))) (check-sat) (pop)
(push) (assert (<= 0 depth)) (assert (<= depth 58)) (assert (> (+ (* depth 4224) 16384) total)) (check-sat) (pop)
; The larger frame maximum is realizable arithmetically; the older 2176
; bound and a 59-frame envelope cannot cover the extended domain.
(push) (assert matcher-domain) (assert (= n 512)) (assert (= argc 8)) (assert (= charge 4224)) (check-sat) (pop)
(push) (assert matcher-domain) (assert (> charge 2176)) (check-sat) (pop)
(push) (assert (= depth 59)) (assert (> (+ (* depth 4224) 16384) total)) (check-sat) (pop)
