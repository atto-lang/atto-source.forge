; Interval hull and compound predicate laws; mathematical model, not lowering.
(set-logic QF_LIA)
(declare-const l Int)(declare-const h Int)(declare-const a Int)(declare-const b Int)
(declare-const c Int)(declare-const d Int)(declare-const k Int)(declare-const x Int)
(define-fun mn ((p Int)(q Int)) Int (ite (< p q) p q))
(define-fun mx ((p Int)(q Int)) Int (ite (> p q) p q))
(define-fun mem ((v Int)(p Int)(q Int)) Bool (and (<= p v)(<= v q)))
(define-fun dom ((p Int)(q Int)) Bool (or (and (= p 1)(= q 0)) (and (<= (- 2147483648) p)(<= p q)(<= q 2147483647))))
(define-fun jl ((p Int)(q Int)(r Int)(s Int)) Int (ite (> p q) r (ite (> r s) p (mn p r))))
(define-fun jh ((p Int)(q Int)(r Int)(s Int)) Int (ite (> p q) s (ite (> r s) q (mx q s))))
(assert (and (dom l h)(dom a b)(dom c d)(mem k (- 2147483648) 2147483647)))
; Hull is commutative, associative, idempotent and preserves bottom identity.
(push)(assert (or (distinct (jl l h a b) (jl a b l h))(distinct (jh l h a b) (jh a b l h))))(check-sat)(pop)
(push)(assert (or (distinct (jl (jl l h a b) (jh l h a b) c d) (jl l h (jl a b c d) (jh a b c d))) (distinct (jh (jl l h a b) (jh l h a b) c d) (jh l h (jl a b c d) (jh a b c d)))))(check-sat)(pop)
(push)(assert (or (distinct (jl l h l h) l)(distinct (jh l h l h) h)))(check-sat)(pop)
(push)(assert (or (distinct (jl l h 1 0) l)(distinct (jh l h 1 0) h)))(check-sat)(pop)
; Sequential refinement for x < k AND x >= 0.
(push)(assert (mem x l h))(assert (< x k))(assert (>= x 0))(assert (not (mem x (mx l 0) (mn h (- k 1)))))(check-sat)(pop)
; Alternative refinement is sound for x < k OR x >= 0.
(push)(assert (mem x l h))(assert (or (< x k)(>= x 0)))(assert (not (mem x (jl l (mn h (- k 1)) (mx l 0) h) (jh l (mn h (- k 1)) (mx l 0) h))))(check-sat)(pop)
; Controls: intersection instead of hull, and an incorrect strict conjunct.
(push)(assert (mem x l h))(assert (or (< x k)(>= x 0)))(assert (not (mem x (mx l 0) (mn h (- k 1)))))(check-sat)(pop)
(push)(assert (mem x l h))(assert (< x k))(assert (= x 0))(assert (not (mem x (mx l 1) (mn h (- k 1)))))(check-sat)(pop)
