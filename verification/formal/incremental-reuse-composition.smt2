; Abstract combined process-local reuse decision, not compiler refinement.
(set-logic QF_UF)
(declare-const present Bool)
(declare-const cold Bool)
(declare-const sameSource Bool)
(declare-const sameTarget Bool)
(declare-const sameIR Bool)
(declare-const parseOK Bool)
(define-fun exact () Bool (and present (not cold) sameSource))
(define-fun checked () Bool (or exact parseOK))
(define-fun asmHit () Bool (and checked present (not cold) sameTarget (or exact sameIR)))
; Changed source never hits without successful parsing.
(push) (assert asmHit) (assert (not sameSource)) (assert (not parseOK)) (check-sat) (pop)
; Cold requests never reuse assembly or checked IR.
(push) (assert cold) (assert (or exact asmHit)) (check-sat) (pop)
; Target changes never reuse assembly.
(push) (assert asmHit) (assert (not sameTarget)) (check-sat) (pop)
; Changed-source assembly reuse requires IR equality.
(push) (assert asmHit) (assert (not sameSource)) (assert (not sameIR)) (check-sat) (pop)
; Nonvacuity: changed formatting can hit after parsing.
(push) (assert asmHit) (assert (not sameSource)) (check-sat) (pop)
; Nonvacuity: same source may reuse checked IR across targets.
(push) (assert exact) (assert (not sameTarget)) (assert (not asmHit)) (check-sat) (pop)
; Mutant: comparing target and IR without checking changed source is unsafe.
(push) (assert (and present (not cold) sameTarget sameIR (not sameSource) (not parseOK))) (assert (not asmHit)) (check-sat) (pop)
