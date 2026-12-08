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

## Opt-in scheduler lifecycle integration candidate

The existing single-carrier scheduler is now parameterized by a compile-time
coverage capacity; its legacy alias selects zero and discards probe calls
with if constexpr. Enabled mode records host Enter/Return/Cancel/Fault/Retire
counts in the Actor object (not the stack). Successful map insertion is
followed by roster admission before publishing the ActorRef; rejection erases
the unstarted actor. All four successful erasure paths converge on a single
retirement helper: close, stop/quiesce, purge, submit receipt, erase. Internal
receipt failure poisons export. Freeze and snapshot are owner-only and outside
dispatch; no snapshot while live actors remain. IDs remain run-local monotonic.
The policy test ran locally in five C++20 compiler/sanitizer configurations;
full actual scheduler CTest is source-authored but NOT_EXECUTED. No guest
coverage map, AOT artifact equivalence, or zero-disabled-binary-overhead claim.

### Local exact-file execution evidence

Reconstructed the exact public scheduler and transitive source dependencies
from GitHub connector reads, checking every Git blob SHA. The actual stackful
scheduler test (not a substitute scheduler) passed GCC/Clang O0/O2 and
Clang ASan+UBSan; ASan reports its known makecontext/swapcontext limitation.
Extended tests verify cancellation faults still retire siblings, foreign
carrier rejection, ordinary coverage-disabled dispatch, and quota refund.
The current test blob 37a7d755725195a293a473761781355c2a619808 passed all five
builds. Mutation script detects all seven actual compile-and-execute mutants;
compile failures and timeouts are not counted. SMT transaction model has six
UNSAT properties and two SAT controls. Full CMake build, guest AOT lowering,
semantic cleanup coverage and source workflow execution remain unverified.

### Shutdown fault fail-closed refinement

A fault while STOP unwinds now poisons the coverage session permanently.
All siblings still retire; no complete snapshot is returned, and the explicit
coverage_failed() owner-only query distinguishes poisoned from merely pending.
An ordinary handler fault is a counted event, not a successful semantic test;
this host census never certifies guest cleanup or run-passed status.
Current scheduler/test/policy blobs were re-executed with GCC/Clang O0/O2
and ASan+UBSan, 5/5 actual scheduler builds and 5/5 policy builds. ASan
warns about makecontext/swapcontext support. All eight compiled mutants
(including a shutdown fault that incorrectly qualifies) were detected.

### Recovery and publication boundary

PR #410 merged earlier head 5f01fd86, before the scheduler integration was
included. This follow-up recovers the tested source changes and separates
repeatable owner-only diagnostic snapshots from one-time local publication.
Pending and repeated publication leave output unchanged. Saturated publication
is still incomplete evidence. External durable exactly-once delivery is not
provided. Current source and transitive dependency blob hashes verified; five
actual scheduler and five policy builds passed GCC/Clang O0/O2 and ASan+UBSan.
Nine compiled scheduler mutants detected, including duplicate publication.
ASan ucontext warning remains. Whole CMake, hosted CI and guest AOT unverified.
