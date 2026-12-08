; Abstract checked nested-guard control flow. Trap codes are disjoint from
; Boolean outcomes and each selected terminal result. Conditions are pure
; except for checked faults. This does not prove native instruction refinement.
(set-logic QF_BV)
(declare-const outer (_ BitVec 2))
(declare-const inner (_ BitVec 2))
(define-fun valid ((c (_ BitVec 2))) Bool (bvule c #b10))
(assert (and (valid outer) (valid inner)))
; false=0 true=1 trap=2, result 0 outer fault, 1 inner fault,
; 2 outer continuation, 3 inner failure, 4 inner continuation.
(define-fun lowered () (_ BitVec 3)
 (ite (= outer #b10) #b000
 (ite (= outer #b01) #b010
 (ite (= inner #b10) #b001
 (ite (= inner #b00) #b011 #b100)))))
(define-fun p0 () Bool (= outer #b10))
(define-fun p1 () Bool (and (= outer #b00) (= inner #b10)))
(define-fun p2 () Bool (= outer #b01))
(define-fun p3 () Bool (and (= outer #b00) (= inner #b00)))
(define-fun p4 () Bool (and (= outer #b00) (= inner #b01)))
(echo "path-exhaustiveness")
(push)(assert (not (or p0 p1 p2 p3 p4)))(check-sat)(pop)
(echo "path-exclusivity")
(push)(assert (or (and p0 p1) (and p0 p2) (and p0 p3) (and p0 p4) (and p1 p2) (and p1 p3) (and p1 p4) (and p2 p3) (and p2 p4) (and p3 p4)))(check-sat)(pop)
(echo "lowered-path-refinement")
(push)(assert (or (and p0 (distinct lowered #b000)) (and p1 (distinct lowered #b001)) (and p2 (distinct lowered #b010)) (and p3 (distinct lowered #b011)) (and p4 (distinct lowered #b100))))(check-sat)(pop)
(echo "unselected-inner-trap-is-inert")
(push)(assert (= outer #b01))(assert (= inner #b10))(assert (distinct lowered #b010))(check-sat)(pop)
(echo "selected-inner-trap-witness")
(push)(assert p1)(assert (= lowered #b001))(check-sat)(pop)
(echo "unselected-inner-trap-witness")
(push)(assert p2)(assert (= inner #b10))(assert (= lowered #b010))(check-sat)(pop)
