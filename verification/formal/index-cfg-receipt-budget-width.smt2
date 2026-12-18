; Abstract non-wrapping integer accounting at unsigned 64-bit bounds.
(set-logic QF_LIA)
(declare-const cap Int)
(declare-const raw Int)
(declare-const quotes Int)
(define-fun max64 () Int 18446744073709551615)
(assert (and (<= 0 cap max64) (<= 0 quotes raw max64)))
(define-fun admit () Bool (and (>= cap 3) (<= raw (- cap 3)) (<= quotes (- cap 3 raw))))
(define-fun cost () Int (+ raw quotes 3))
(push) (assert (distinct admit (<= cost cap))) (check-sat) (pop)
(push) (assert admit) (assert (> cost max64)) (check-sat) (pop)
(push) (assert admit) (assert (>= (- cost 1) cap)) (check-sat) (pop)
; Fixed-width wrapping mutant: one full modulus is lost.
(push) (assert (= raw max64)) (assert (= quotes 0)) (assert (= cap 2))
(assert (<= (- cost (+ max64 1)) cap)) (assert (> cost cap)) (check-sat) (pop)
; Omitted newline: exact-fit body is an oversized wire receipt.
(push) (assert (= cap 4)) (assert (= raw 1)) (assert (= quotes 1))
(assert (<= (- cost 1) cap)) (assert (not admit)) (check-sat) (pop)
