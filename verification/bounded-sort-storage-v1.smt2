; Local storage geometry and signed compare-exchange obligations.
; Assumes exclusive live aligned span, valid stack frame and no intervening call.
(set-logic ALL)
(declare-const n Int)
(declare-const p Int)
(declare-const j Int)
(define-fun valid () Bool (and (<= 1 n 16) (<= 1 p) (< p n) (<= 0 j) (< j (- n p))))
(define-fun frame () Int (* 16 (div (+ (* 8 (+ n 1)) 15) 16)))
(define-fun l () Int (* 8 j))
(define-fun r () Int (* 8 (+ j 1)))
(define-fun sl () Int (- (* 8 (+ j 2))))
(define-fun sr () Int (- (* 8 (+ j 3))))
; both heap cells contained
(push)(assert valid)(assert (or (< l 0) (> (+ r 8) (* 8 n))))(check-sat)(pop)
; adjacent heap intervals disjoint
(push)(assert valid)(assert (> (+ l 8) r))(check-sat)(pop)
; both stack cells contained and avoid selector slot [-8,0)
(push)(assert valid)(assert (or (< sr (- frame)) (> (+ sl 8) (- 8))))(check-sat)(pop)
; stack frame aligned, bounded
(push)(assert (<= 1 n 16))(assert (or (distinct (mod frame 16) 0) (< frame (* 8 (+ n 1))) (> frame 144)))(check-sat)(pop)
(declare-const a (_ BitVec 64))
(declare-const b (_ BitVec 64))
(declare-const desc Bool)
(define-fun swap () Bool (ite desc (bvslt a b) (bvsgt a b)))
(define-fun x () (_ BitVec 64) (ite swap b a))
(define-fun y () (_ BitVec 64) (ite swap a b))
; signed ordering in both directions
(push)(assert (ite desc (bvslt x y) (bvsgt x y)))(check-sat)(pop)
; pair permutation
(push)(assert (not (or (and (= x a) (= y b)) (and (= x b) (= y a)))))(check-sat)(pop)
; strict equality never swaps
(push)(assert (= a b))(assert swap)(check-sat)(pop)
; mutant: stack addressing in 16 byte Heap32 frame escapes
(push)(assert valid)(assert (< sr (- 16)))(check-sat)(pop)
; mutant: unsigned compare differs from signed order
(push)(assert (distinct (bvugt a b) (bvsgt a b)))(check-sat)(pop)
; mutant: subtraction-based signed sign test wraps
(push)(assert (distinct (bvsgt (bvsub a b) (_ bv0 64)) (bvsgt a b)))(check-sat)(pop)
