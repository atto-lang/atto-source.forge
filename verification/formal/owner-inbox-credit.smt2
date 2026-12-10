; Serialized abstract inbox transitions; not a C++ memory-order proof.
(set-logic QF_LIA)
(declare-const cap Int)
(declare-const q Int)
(declare-const a Int)
(declare-const sealed Bool)
(declare-const admitted Int)
(declare-const finished Int)
(assert (and (> cap 0) (<= 0 q) (<= 0 a) (<= a 1) (<= (+ q a) cap)
             (<= 0 finished) (= admitted (+ finished q a))))
(define-fun post () Bool (and (not sealed) (< (+ q a) cap)))
(define-fun begin () Bool (and (= a 0) (> q 0)))
(define-fun complete () Bool (= a 1))
; Post preserves total outstanding credit and admitted/finished conservation.
(push) (assert post)
(assert (not (and (<= (+ q 1 a) cap) (= (+ admitted 1) (+ finished q 1 a))))) (check-sat) (pop)
; Begin transfers one queued credit to active credit without losing it.
(push) (assert begin)
(assert (not (and (>= (- q 1) 0) (= (+ (- q 1) 1) (+ q a)) (= admitted (+ finished (- q 1) 1))))) (check-sat) (pop)
; Complete/throw releases exactly one active credit.
(push) (assert complete)
(assert (not (and (<= q cap) (= admitted (+ finished 1 q))))) (check-sat) (pop)
; Sealing never admits another record.
(push) (assert sealed) (assert post) (check-sat) (pop)
; Drained observation implies no outstanding admitted records.
(push) (assert (and sealed (= q 0) (= a 0))) (assert (distinct admitted finished)) (check-sat) (pop)
; Mutant: queue-only capacity check accepts beyond total credit.
(push) (assert (and (not sealed) (< q cap) (> (+ q a 1) cap))) (check-sat) (pop)
; Mutant: treating an empty queue as drained while callback is active.
(push) (assert (and sealed (= q 0) (= a 1) (> admitted finished))) (check-sat) (pop)
