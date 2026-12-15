; One timer identity under the SharedReactorPool gate; abstract transition model.
; No fairness, timer-wheel refinement, thread scheduling or guest execution claim.
(set-logic QF_LIA)
(declare-const s Int)
(declare-const t Int)
(declare-const q Int)
(declare-const q2 Int)
(declare-const runs Int)
(declare-const runs2 Int)
(declare-const closed Bool)
(declare-const closed2 Bool)
(declare-const due Bool)
(declare-const op Int)
; 0 unused, 1 pending, 2 queued, 3 executing, 4 done, 5 revoked.
; 0 arm, 1 promote, 2 cancel, 3 seal, 4 dequeue, 5 complete, 6 stutter.
(define-fun inv ((a Int) (n Int) (r Int) (c Bool)) Bool
  (and (<= 0 a) (<= a 5) (<= 0 n) (<= n 1024)
       (<= 0 r) (<= r 1) (= (= r 1) (or (= a 3) (= a 4)))
       (=> (= a 2) (> n 0)) (=> c (distinct a 1))))
(define-fun step () Bool
  (or (and (= op 0) (not closed) (= s 0) (= t 1) (= q2 q) (= runs2 runs) (= closed2 closed))
      (and (= op 1) (not closed) (= s 1) due (< q 1024) (= t 2) (= q2 (+ q 1)) (= runs2 runs) (= closed2 closed))
      (and (= op 2) (not closed) (= s 1) (= t 5) (= q2 q) (= runs2 runs) (= closed2 closed))
      (and (= op 3) closed2 (= t (ite (= s 1) 5 s)) (= q2 q) (= runs2 runs))
      (and (= op 4) (= s 2) (> q 0) (= t 3) (= q2 (- q 1)) (= runs2 (+ runs 1)) (= closed2 closed))
      (and (= op 5) (= s 3) (= t 4) (= q2 q) (= runs2 runs) (= closed2 closed))
      (and (= op 6) (= t s) (= q2 q) (= runs2 runs) (= closed2 closed))))
; Inductive safety: capacity, single dispatch, no pending identity after seal.
(push) (assert (inv s q runs closed)) (assert step) (assert (not (inv t q2 runs2 closed2))) (check-sat) (pop)
; Cancellation and completion are terminal for this identity.
(push) (assert (inv s q runs closed)) (assert step) (assert (or (= s 4) (= s 5))) (assert (distinct s t)) (check-sat) (pop)
; Seal cannot discard already admitted or executing work.
(push) (assert (inv s q runs closed)) (assert step) (assert (= op 3)) (assert (or (= s 2) (= s 3))) (assert (distinct s t)) (check-sat) (pop)
; Closed admission cannot create a pending or newly queued identity.
(push) (assert (inv s q runs closed)) (assert step) (assert closed) (assert (or (= op 0) (= op 1))) (check-sat) (pop)
; Full queue or a not-due timer cannot be promoted.
(push) (assert (inv s q runs closed)) (assert step) (assert (= op 1)) (assert (or (= q 1024) (not due))) (check-sat) (pop)
; Nonvacuity: committed work can still dispatch after close.
(push) (assert (inv s q runs closed)) (assert step) (assert closed) (assert (= op 4)) (check-sat) (pop)
; Mutant: promotion without a capacity guard overflows a full queue.
(push) (assert (inv s q runs closed)) (assert (not closed)) (assert (= s 1)) (assert due) (assert (= q 1024)) (assert (= t 2)) (assert (= q2 (+ q 1))) (assert (= runs2 runs)) (assert (= closed2 closed)) (assert (not (inv t q2 runs2 closed2))) (check-sat) (pop)
; Mutant: sealing a queued identity discards committed work.
(push) (assert (inv s q runs closed)) (assert (not closed)) (assert (= s 2)) (assert closed2) (assert (= t 5)) (assert (= q2 (- q 1))) (assert (= runs2 runs)) (assert (inv t q2 runs2 closed2)) (check-sat) (pop)
