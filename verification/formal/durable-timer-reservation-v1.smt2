; Logical retained-byte reservation accounting only; serialized atomic transactions.
; Legacy unreserved receipts can fail admission; no SQLite or scheduler refinement.
(set-logic QF_LIA)
(declare-const other Int)
(declare-const payload Int)
(declare-const reserve Int)
(declare-const receipt Int)
(declare-const cap Int)
(define-fun domain () Bool (and (<= 0 other) (<= 0 payload) (<= payload 65536)
  (<= 12 reserve) (<= reserve 1114112) (<= 0 receipt) (<= receipt reserve)
  (or (= cap 67108864) (= cap 1073741824))))
(define-fun pending () Int (+ other payload reserve))
(define-fun consumed () Int (+ other payload receipt))
(define-fun cancelled () Int (+ other payload))
; Admission of a reservation preserves capacity after any covered receipt.
(push) (assert domain) (assert (<= pending cap)) (assert (> consumed cap)) (check-sat) (pop)
; Consuming cannot increase charged bytes.
(push) (assert domain) (assert (> consumed pending)) (check-sat) (pop)
; Cancellation cannot increase charged bytes.
(push) (assert domain) (assert (> cancelled pending)) (check-sat) (pop)
; Replacing the reservation releases the exact unused byte count.
(push) (assert domain) (assert (distinct (- pending consumed) (- reserve receipt))) (check-sat) (pop)
; Exact fit and cancellation release are reachable.
(push) (assert domain) (assert (= pending cap)) (assert (= receipt reserve)) (check-sat) (pop)
(push) (assert domain) (assert (= pending cap)) (assert (< cancelled cap)) (check-sat) (pop)
; Mutation: omit reservation in admission; a covered receipt may exceed cap.
(push) (assert domain) (assert (<= cancelled cap)) (assert (> consumed cap)) (check-sat) (pop)
; Mutation: permit receipt larger than reservation at exact fit.
(push) (assert (<= 0 other)) (assert (<= 0 payload)) (assert (<= 12 reserve))
(assert (= pending cap)) (assert (> receipt reserve)) (assert (> consumed cap)) (check-sat) (pop)
