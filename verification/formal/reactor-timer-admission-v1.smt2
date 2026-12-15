; Abstract single-ticket, bounded-ready-queue transition relation.
; Serialized by the reactor gate. No C++ refinement or liveness claim.
(set-logic QF_LIA)
(declare-const cap Int)
(declare-const s Int)
(declare-const t Int)
(declare-const q Int)
(declare-const q2 Int)
(declare-const count Int)
(declare-const count2 Int)
(declare-const closed Bool)
(declare-const closed2 Bool)
(declare-const due Bool)
(declare-const ticket_matches Bool)
(declare-const action Int)
; 0 unused, 1 pending, 2 queued, 3 running, 4 completed, 5 revoked.
; Every transition preserves a ticket identity: rearming allocates another identity.
(define-fun inv ((phase Int) (ready Int) (calls Int) (sealed Bool)) Bool
  (and (> cap 0) (<= 0 phase) (<= phase 5) (<= 0 ready) (<= ready cap)
       (= calls (ite (= phase 4) 1 0))
       (=> (= phase 2) (> ready 0))
       (=> sealed (not (= phase 1)))))
(define-fun transition () Bool
 (or
  ; Arm a fresh ticket.
  (and (= action 0) (= s 0) (not closed) (= t 1) (= q2 q) (= count2 count) (= closed2 closed))
  ; Promote an expired timer only into an available ready slot.
  (and (= action 1) (= s 1) due (not closed) (< q cap) (= t 2) (= q2 (+ q 1)) (= count2 count) (= closed2 closed))
  ; Claim queued work even after seal.
  (and (= action 2) (= s 2) (> q 0) (= t 3) (= q2 (- q 1)) (= count2 count) (= closed2 closed))
  ; Complete the callback once.
  (and (= action 3) (= s 3) (= t 4) (= q2 q) (= count2 (+ count 1)) (= closed2 closed))
  ; Revoke only an exact pending ticket.
  (and (= action 4) (= s 1) ticket_matches (not closed) (= t 5) (= q2 q) (= count2 count) (= closed2 closed))
  ; Seal revokes pending but preserves committed queued/running work.
  (and (= action 5) (= t (ite (= s 1) 5 s)) (= q2 q) (= count2 count) closed2)
  ; An independent producer can use an unoccupied slot only before seal.
  (and (= action 6) (not closed) (< q cap) (= t s) (= q2 (+ q 1)) (= count2 count) (= closed2 closed))
  ; Another worker cannot consume this ticket's queue slot.
  (and (= action 7) (> q (ite (= s 2) 1 0)) (= t s) (= q2 (- q 1)) (= count2 count) (= closed2 closed))))
(assert (inv s q count closed))
; Inductive preservation of queue bounds, at-most-once and sealed-state invariant.
(push) (assert transition) (assert (not (inv t q2 count2 closed2))) (check-sat) (pop)
; No successful stale/foreign-ticket cancellation.
(push) (assert transition) (assert (= action 4)) (assert (not ticket_matches)) (check-sat) (pop)
; No cancellation after commitment.
(push) (assert transition) (assert (= action 4)) (assert (or (= s 2) (= s 3) (= s 4))) (check-sat) (pop)
; Revoked or completed identities cannot be reactivated.
(push) (assert transition) (assert (or (= s 4) (= s 5))) (assert (distinct s t)) (check-sat) (pop)
; Sealing does not discard already admitted work.
(push) (assert transition) (assert (= action 5)) (assert (or (= s 2) (= s 3))) (assert (or (distinct t s) (distinct q2 q))) (check-sat) (pop)
; No new timer promotion/admission after closure.
(push) (assert transition) (assert closed) (assert (or (= action 0) (= action 1) (= action 6))) (check-sat) (pop)
; Witness: queued work can be claimed after seal.
(push) (assert transition) (assert closed) (assert (= s 2)) (assert (= action 2)) (check-sat) (pop)
; Witness: exact pending ticket may be cancelled.
(push) (assert transition) (assert (= action 4)) (check-sat) (pop)
; Mutation control: omitting available-slot guard allows overflow.
(push) (assert (= s 1)) (assert (not closed)) (assert due) (assert (= q cap)) (assert (= t 2)) (assert (= q2 (+ q 1))) (assert (> q2 cap)) (check-sat) (pop)
