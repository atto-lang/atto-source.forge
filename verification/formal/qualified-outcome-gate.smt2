; Abstract Forge qualified scalar outcome adapter. Not compiler refinement.
(set-logic QF_BV)
(declare-const tag (_ BitVec 64))
(declare-const effect (_ BitVec 64))
(declare-const value (_ BitVec 64))
(define-fun zero () (_ BitVec 64) (_ bv0 64))
(define-fun bad-tag () (_ BitVec 64) (_ bv65539 64))
(define-fun out-effect () (_ BitVec 64)
  (ite (distinct effect zero) effect (ite (distinct tag zero) bad-tag zero)))
(define-fun out-value () (_ BitVec 64)
  (ite (= out-effect zero) value zero))
; Success is exactly zero effect and zero tag.
(push) (assert (distinct (= out-effect zero) (and (= effect zero) (= tag zero)))) (check-sat) (pop)
; A provider effect has precedence over an invalid tag.
(push) (assert (distinct effect zero)) (assert (distinct out-effect effect)) (check-sat) (pop)
; Invalid scalar tag rejects when no provider effect exists.
(push) (assert (= effect zero)) (assert (distinct tag zero)) (assert (distinct out-effect bad-tag)) (check-sat) (pop)
; No result value is consumed on failure.
(push) (assert (distinct out-effect zero)) (assert (distinct out-value zero)) (check-sat) (pop)
; Successful outcome preserves arbitrary 64-bit payload.
(push) (assert (= effect zero)) (assert (= tag zero)) (assert (distinct out-value value)) (check-sat) (pop)
; Nonvacuity and mutation witnesses.
(push) (assert (= effect zero)) (assert (= tag zero)) (assert (distinct value zero)) (check-sat) (pop)
(push) (assert (= effect zero)) (assert (distinct tag zero)) (assert (distinct out-effect zero)) (check-sat) (pop)
(push) (assert (distinct effect zero)) (assert (distinct tag zero)) (assert (distinct effect bad-tag)) (check-sat) (pop)
