; Finite guard selection contract, no compiler refinement claim.
(set-logic QF_BV)
(declare-const matches (_ BitVec 6))
(declare-const guards (_ BitVec 6))
(define-fun first ((m (_ BitVec 6))) (_ BitVec 6) (bvand m (bvneg m)))
(define-fun scan ((m (_ BitVec 6))) (_ BitVec 6)
 (ite (not (= (bvand m #b000001) #b000000)) #b000001
 (ite (not (= (bvand m #b000010) #b000000)) #b000010
 (ite (not (= (bvand m #b000100) #b000000)) #b000100
 (ite (not (= (bvand m #b001000) #b000000)) #b001000
 (ite (not (= (bvand m #b010000) #b000000)) #b010000
 (ite (not (= (bvand m #b100000) #b000000)) #b100000 #b000000)))))))
(define-fun accepts ((m (_ BitVec 6)) (g (_ BitVec 6))) Bool
 (not (= (bvand (first m) g) #b000000)))
; Independent scan and bit-vector least-set-bit must select the same witness.
(push)
(assert (not (= (first matches) (scan matches))))
(check-sat)
(pop)
; No match never invokes/accepts a guard.
(push)
(assert (= matches #b000000))
(assert (accepts matches guards))
(check-sat)
(pop)
; If the selected guard fails, later successful guards cannot change the result.
(push)
(assert (= (bvand (scan matches) guards) #b000000))
(assert (accepts matches guards))
(check-sat)
(pop)
; Nonvacuity: a valid first witness can pass.
(push)
(assert (accepts matches guards))
(check-sat)
(pop)
; Mutation control: retrying later matches changes the observable result.
(push)
(assert (not (accepts matches guards)))
(assert (not (= (bvand matches guards) #b000000)))
(check-sat)
(pop)
