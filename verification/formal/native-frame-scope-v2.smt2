; Abstract x86-64 scalar frame arithmetic; not an instruction-level proof.
(set-logic QF_LIA)
(declare-const n Int)
(declare-const i Int)
(declare-const j Int)
(declare-const a Int)
(define-fun alloc () Int (* 16 (div (+ (* 8 (+ 9 n)) 15) 16)))
(define-fun out () Int (* 16 (div (+ (* 8 (ite (> a 4) (- a 4) 0)) 15) 16)))
(define-fun slot ((k Int)) Int (* 8 (+ k 10)))
(assert (and (<= 1 n) (<= n 256) (<= 0 i) (< i n) (<= 0 j) (< j n) (<= 0 a) (<= a 8)))
; Node slots fully inside allocated frame, beyond eight parameters and depth.
(push) (assert (not (and (<= 80 (slot i)) (<= (slot i) alloc)))) (check-sat) (pop)
; Distinct node slots cannot overlap eight-byte cells.
(push) (assert (distinct i j)) (assert (< (ite (< i j) (- (slot j) (slot i)) (- (slot i) (slot j))) 8)) (check-sat) (pop)
; Stack arguments occupy a bounded, aligned outgoing area.
(push) (assert (not (and (<= (* 8 (ite (> a 4) (- a 4) 0)) out) (<= out 32) (= (mod out 16) 0)))) (check-sat) (pop)
; Frame allocation and saved frame/return words have a conservative bound.
(push) (assert (> (+ alloc out 16) 2176)) (check-sat) (pop)
; Allocation without rounding can break ABI alignment.
(push) (assert (distinct (mod (* 8 (+ 9 n)) 16) 0)) (check-sat) (pop)
; Using a node offset one slot too early aliases the depth cell.
(push) (assert (= i 0)) (assert (= (* 8 (+ i 9)) 72)) (check-sat) (pop)
