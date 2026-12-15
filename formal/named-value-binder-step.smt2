; Arbitrary-arity single-step reference for named argument binding.
; Prior-slot invariant is assumed; this is not C++ refinement.
(set-logic QF_AUFLIA)
(declare-const n Int)
(declare-const t Int)
(declare-const p Int)
(declare-const slot Int)
(declare-const named Bool)
(declare-const named-seen Bool)
(declare-const known-label Bool)
(declare-const used (Array Int Bool))
(declare-const bindings (Array Int Int))
(assert (and (<= 0 t) (< t n) (<= 0 p) (< p t)))
(assert (and (<= 0 (select bindings p)) (< (select bindings p) n) (select used (select bindings p))))
(define-fun accept () Bool (and (ite named known-label (and (not named-seen) (= slot t))) (<= 0 slot) (< slot n) (not (select used slot))))
(define-fun next-used () (Array Int Bool) (ite accept (store used slot true) used))
(define-fun next-bindings () (Array Int Int) (ite accept (store bindings t slot) bindings))
; A valid step is possible.
(push)(assert accept)(check-sat)(pop)
; New slot cannot coincide with any prior bound slot.
(push)(assert accept)(assert (= slot (select bindings p)))(check-sat)(pop)
; Prior mapping and occupancy survive any accepted step.
(push)(assert accept)(assert (or (distinct (select next-bindings p) (select bindings p)) (not (select next-used (select bindings p)))))(check-sat)(pop)
; The new source position is bound to exactly its chosen, now used slot.
(push)(assert accept)(assert (or (distinct (select next-bindings t) slot) (not (select next-used slot))))(check-sat)(pop)
; A positional argument cannot follow a named one or bind out of order.
(push)(assert accept)(assert (not named))(assert (or named-seen (distinct slot t)))(check-sat)(pop)
; Rejection preserves the abstract state.
(push)(assert (not accept))(assert (or (distinct next-used used) (distinct next-bindings bindings)))(check-sat)(pop)
; Controls: duplicate slot, unknown named label, and positional after named are feasible rejects.
(push)(assert named)(assert known-label)(assert (= slot (select bindings p)))(assert (not accept))(check-sat)(pop)
(push)(assert named)(assert (not known-label))(assert (not accept))(check-sat)(pop)
(push)(assert (not named))(assert named-seen)(assert (= slot t))(assert (not accept))(check-sat)(pop)
; Unknown labels and invalid slots cannot be admitted.
(push)(assert accept)(assert named)(assert (not known-label))(check-sat)(pop)
(push)(assert accept)(assert (or (< slot 0) (>= slot n)))(check-sat)(pop)
