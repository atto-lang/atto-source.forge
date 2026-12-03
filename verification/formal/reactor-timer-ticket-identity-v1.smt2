; Abstract ticket encoding and slot retirement, not a C/C++ refinement proof.
(set-logic QF_BV)
(declare-const gen (_ BitVec 32))
(declare-const old (_ BitVec 32))
(declare-const slot (_ BitVec 32))
(declare-const other (_ BitVec 32))
(declare-const domain (_ BitVec 64))
(declare-const foreign (_ BitVec 64))
(define-fun maxgen () (_ BitVec 32) #xffffffff)
(define-fun valid-slot ((i (_ BitVec 32))) Bool
  (and (bvuge i #x00000001) (bvule i #x00000100)))
(define-fun handle ((g (_ BitVec 32)) (i (_ BitVec 32))) (_ BitVec 64) (concat g i))
(define-fun nextgen ((g (_ BitVec 32))) (_ BitVec 32)
  (ite (= g maxgen) #x00000000 (bvadd g #x00000001)))
(define-fun accepts ((d (_ BitVec 64)) (h (_ BitVec 64)) (g (_ BitVec 32)) (i (_ BitVec 32)) (live Bool)) Bool
  (and (= d domain) live (distinct g #x00000000) (valid-slot i) (= h (handle g i))))
(assert (and (distinct gen #x00000000) (valid-slot slot) (valid-slot other) (distinct domain #x0000000000000000)))
; The bit layout round-trips without overlap.
(push) (assert (or (distinct ((_ extract 63 32) (handle gen slot)) gen) (distinct ((_ extract 31 0) (handle gen slot)) slot))) (check-sat) (pop)
; Any earlier generation, including the just-released ticket, cannot match a rearmed slot.
(push) (assert (and (distinct old #x00000000) (bvule old gen) (distinct gen maxgen))) (assert (accepts domain (handle old slot) (nextgen gen) slot true)) (check-sat) (pop)
; Different slots cannot alias even at equal generation.
(push) (assert (distinct slot other)) (assert (accepts domain (handle gen other) gen slot true)) (check-sat) (pop)
; Foreign reactor domain cannot cancel a local ticket.
(push) (assert (distinct domain foreign)) (assert (accepts foreign (handle gen slot) gen slot true)) (check-sat) (pop)
; A retired generation cannot be accepted, even with a matching encoded ticket.
(push) (assert (= gen maxgen)) (assert (accepts domain (handle (nextgen gen) slot) (nextgen gen) slot true)) (check-sat) (pop)
; Non-live slot cannot be cancelled.
(push) (assert (accepts domain (handle gen slot) gen slot false)) (check-sat) (pop)
; Positive control: matching live ticket.
(push) (assert (accepts domain (handle gen slot) gen slot true)) (check-sat) (pop)
; Mutation: recycling MAX back to generation one aliases an ancient ticket.
(push) (assert (= gen maxgen)) (assert (= old #x00000001)) (assert (accepts domain (handle old slot) #x00000001 slot true)) (check-sat) (pop)
; Mutation: omitting domain comparison permits a foreign matching handle.
(push) (assert (distinct domain foreign)) (assert (= (handle gen slot) (handle gen slot))) (check-sat) (pop)
