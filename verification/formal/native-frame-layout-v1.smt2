; Forge native scalar frame geometry. Positive offsets measure below RBP.
; Abstract arithmetic only; not a bound on host stack use or guest termination.
(set-logic QF_LIA)
(declare-const n Int)
(declare-const i Int)
(declare-const j Int)
(declare-const p Int)
(declare-const argc Int)
(declare-const depth Int)
(define-fun distance ((x Int)) Int (ite (< x 0) (- x) x))
(define-fun valid_n () Bool (and (<= 1 n) (<= n 256)))
(define-fun valid_i () Bool (and (<= 0 i) (< i n)))
(define-fun valid_j () Bool (and (<= 0 j) (< j n)))
(define-fun valid_p () Bool (and (<= 0 p) (< p 8)))
(define-fun slot ((id Int)) Int (* 8 (+ id 10)))
(define-fun param ((id Int)) Int (* 8 (+ id 1)))
(define-fun frame () Int (* 16 (div (+ (* 8 (+ 9 n)) 15) 16)))
(define-fun outgoing () Int (* 16 (div (+ (* 8 (ite (> argc 4) (- argc 4) 0)) 15) 16)))
; Value slots lie inside the frame.
(push)
(assert (and valid_n valid_i (not (and (<= 8 (slot i)) (<= (slot i) frame)))))
(check-sat)
(pop)
; Distinct value slots occupy disjoint eight-byte words.
(push)
(assert (and valid_n valid_i valid_j (not (= i j)) (< (distance (- (slot i) (slot j))) 8)))
(check-sat)
(pop)
; Parameter slots and depth counter are disjoint from value slots.
(push)
(assert (and valid_n valid_i valid_p (< (distance (- (slot i) (param p))) 8)))
(check-sat)
(pop)
(push)
(assert (and valid_n valid_i (< (distance (- (slot i) 72)) 8)))
(check-sat)
(pop)
; Frame alignment and maximal size.
(push)
(assert (and valid_n (not (and (= (mod frame 16) 0) (<= frame 2128)))))
(check-sat)
(pop)
; Outgoing private argument area: aligned, bounded, sufficiently large.
(push)
(assert (and (<= 0 argc) (<= argc 8) (not (and (= (mod outgoing 16) 0) (<= outgoing 32) (>= outgoing (* 8 (ite (> argc 4) (- argc 4) 0)))))))
(check-sat)
(pop)
; Mutant value offset aliases the reserved depth counter.
(push)
(assert (and valid_n valid_i (= (* 8 (+ i 9)) 72)))
(check-sat)
(pop)
; Worst-case independent frame envelope exceeds 256 KiB at the depth limit.
; 2128 local bytes + saved RBP/return address + 32 outgoing argument bytes.
; SAT is an envelope witness, not a reachable source program or observed overflow.
(push)
(assert (and (<= 1 depth) (<= depth 128) (> (* depth 2176) 262144)))
(check-sat)
(pop)
