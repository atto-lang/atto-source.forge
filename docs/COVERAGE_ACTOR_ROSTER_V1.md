# Coverage actor roster v1 — host-only reference

Fixed-capacity single-owner coordinator retains all admitted incarnation IDs,
including retired actors, within one exact map and run session. Admission must
occur before guest execution, and denial (including exhausted lifetime roster
capacity) must abort admission. Live-actor limit is not lifetime roster limit.
Freeze admissions and submit each bank's final quiescent snapshot exactly
once. Invalid receipts leave aggregate unchanged. Export stays Pending until
the frozen nonempty roster is fully retired. MAX is loss, including exact MAX.

Not yet attached to ActorCooperativeScheduler. All normal, graceful,
STOP-before-start, cancellation and exception retirement paths must submit
receipts before erasure. Require fresh incarnation IDs on restart, prevent
admission after freeze, and bind identity to the trusted scheduler. Failed or
lost receipts must make qualification incomplete. Single-owner access only.
No guest instrumentation or whole-compiler qualification claimed.

Independent host oracle retains receipts and sums widened integers at export;
implementation folds immediately. Five local Clang/GCC O0/O2 and ASan/UBSan
builds passed 74 oracle states, 1110 outgoing transitions per build, and
explicit loss/replay controls. Six temporary mutated headers detected: late
admission, duplicate receipt, unfrozen export, foreign session, wrapping sum,
early export. Bounded model-guided tests, not an unbounded scheduler proof.

Ordered incarnation lookup uses binary search; retirement of a missing ID between admitted IDs cannot modify aggregation. The model and native tests are a host-only reference, not release-gate certification.
