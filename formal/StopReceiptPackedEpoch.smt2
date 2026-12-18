; Bit-vector refinement of the standalone Forge STOP CAS reference packing.
; 53-bit epoch in high bits, 11-bit payload in low bits. Not a concurrency proof.
(set-logic QF_BV)
(declare-const e (_ BitVec 53))
(declare-const f (_ BitVec 53))
(declare-const p (_ BitVec 11))
(declare-const q (_ BitVec 11))
(define-fun z () (_ BitVec 53) (_ bv0 53))
(define-fun one () (_ BitVec 53) (_ bv1 53))
(define-fun limit () (_ BitVec 53) (bvnot z))
(define-fun pack ((epoch (_ BitVec 53)) (payload (_ BitVec 11))) (_ BitVec 64) (concat epoch payload))
(define-fun hi ((word (_ BitVec 64))) (_ BitVec 53) ((_ extract 63 11) word))
(define-fun lo ((word (_ BitVec 64))) (_ BitVec 11) ((_ extract 10 0) word))
(define-fun restart ((epoch (_ BitVec 53))) (_ BitVec 53) (ite (= epoch limit) epoch (bvadd epoch one)))
; Exact field round trips, injective full-width encoding.
(push) (assert (distinct (hi (pack e p)) e)) (check-sat) (pop)
(push) (assert (distinct (lo (pack e p)) p)) (check-sat) (pop)
(push) (assert (= (pack e p) (pack f q))) (assert (or (distinct e f) (distinct p q))) (check-sat) (pop)
; Updating only payload cannot change the epoch.
(push) (assert (distinct (hi (pack e p)) (hi (pack e q)))) (check-sat) (pop)
; A valid restart strictly increases the epoch, and cannot wrap to zero.
(push) (assert (distinct e z)) (assert (distinct e limit)) (assert (not (bvugt (restart e) e))) (check-sat) (pop)
(push) (assert (distinct e z)) (assert (= (restart e) z)) (check-sat) (pop)
(push) (assert (= e limit)) (assert (distinct (restart e) e)) (check-sat) (pop)
; Any strictly earlier epoch cannot match after another admitted restart.
(push) (assert (bvult f e)) (assert (distinct e limit)) (assert (= f (hi (pack (restart e) q)))) (check-sat) (pop)
; Negative controls: epoch truncation, epoch omission, unchecked increment.
(push) (assert (distinct e f)) (assert (= ((_ extract 31 0) e) ((_ extract 31 0) f))) (check-sat) (pop)
(push) (assert (distinct e f)) (assert (= p q)) (assert (= (lo (pack e p)) (lo (pack f q)))) (check-sat) (pop)
(push) (assert (= e limit)) (assert (= (bvadd e one) z)) (check-sat) (pop)
