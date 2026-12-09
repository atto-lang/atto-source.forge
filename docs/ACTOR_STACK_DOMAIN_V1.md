# Forge native actor stack domain v1 (host substrate)

**Evidence class:** host callback execution on a real separate native stack;
**NOT** compiled AttoLang/Oreslang `define actor` execution, a guest scheduler,
security sandbox, self-hosted compiler, hard-real-time certification, or
Java/LLVM semantic parity.

## Implemented in this draft

- Linux x86-64 only: each `ActorStackDomain` owns a distinct `mmap` region with
  an independent writable stack between two `PROT_NONE` guard pages. It uses
  `getcontext` / `makecontext` / `swapcontext` to execute a C++ callback on that
  actor's stack, rather than merely allocating an unused stack buffer.
- Real bounded, zero-initialized per-actor byte heap. Opaque local handles
  include a domain incarnation; loads, writes, allocations and retirements
  require the current actor's live turn. Foreign, retired, out-of-bounds, and
  outside-turn operations fail closed. No raw heap pointers escape the API.
- Calls are exclusive on each physical carrier (TLS). Nested cross-actor calls
  are denied rather than silently executing inside another actor's turn.
  Contexts are thread-affine and cannot migrate across worker threads.
- Callback exceptions unwind inside their own actor stack and are delivered
  back to the trusted caller; the callback may run again in a later turn.
- Explicit STOP rejects subsequent turns and wipes mapped stack bytes and
  actor heap bytes before release. Destruction while executing is prohibited.
- The trusted byte allocator uses fixed metadata and first-fit contiguous
  gap reuse in O(kMaxSlots). Release wipes bytes before reuse and advances
  slot generation on next admission. Saturated slots retire permanently.
  No raw heap pointer or typed borrow escapes; typed destructor/loan
  integration is still required. Fragmentation may deny an allocation.

## Tests and limitations

**Negative containment baseline:** overflowing a native actor stack currently faults the process if run in-process. A forked child guard-page SIGSEGV is only evidence of process isolation, not actor-only containment. Ordinary callback exceptions and logical checked-frame terminal overflow must be distinguished from physical stack faults. `ActorCheckedFrameBudget` is a host-only reference with non-recycling incarnation authority; compiler insertion before each activation and scheduler observation of terminal PANIC remain required. The portable checked-frame test exercises LIFO, stale and foreign receipt denial, quota exhaustion and terminal latching.

`verification/actor_stack_domain_test.cpp` covers actual callback stack
addresses, distinct actor stacks, per-actor persisted heap state, foreign
handle and nested dispatch rejection, out-of-bounds access, stale handle
retirement, callback exception recovery, wrong-carrier admission, STOP,
invalid budgets, and a child-process guard-page SIGSEGV negative test.

Run the source CTest on Linux x86-64:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --target oresforge_actor_stack_domain --parallel
ctest --test-dir build -R '^forge_actor_stack_domain_host_v1$' --output-on-failure
```

Optional standalone sanitizer command, with the known ASan `ucontext`
limitation and fake-stack address substitution disabled for this test:

```sh
c++ -std=c++20 -O1 -g -Wall -Wextra -Wpedantic -Werror -UNDEBUG \
  -fsanitize=address,undefined -fno-omit-frame-pointer -I. \
  verification/actor_stack_domain_test.cpp -pthread -o /tmp/actor_stack_domain_test
ASAN_OPTIONS=detect_stack_use_after_return=0 /tmp/actor_stack_domain_test
```

ASan itself warns that `makecontext`/`swapcontext` are not fully supported.
Therefore sanitizer passes do **not** certify fiber correctness. The normal
O0/O2 GCC/Clang and guard-fault negative tests are independent evidence.
The API is a trusted-host prototype, not a malicious-native-code boundary.
On other OS/architectures this header intentionally refuses compilation;
CMake does not register this test there.

## Required parity integration gates (still NOT_EXECUTED for this draft)

1. Integrate the existing Forge actor-owned arena work (PR #117) and bounded
   scalar actor lifecycle work (PR #101), preserving their incarnation and
   STOP/loan semantics rather than replacing them with this minimal heap.
2. Bind source `define actor` parsing, type checks and native lowering to a
   stable Actor ABI. Compiled source guest callbacks—not just C++ callbacks—
   must execute on actor stacks, with constructor/receive/teardown evidence.
3. Add true suspend/resume, frame pinning across `await` / `select`, lifetime
   and cancellation semantics; this first revision runs each turn to return.
4. Prove `rt borrow`, `rt take`, `rt share`, sealed `critical-read` and
   `critical-write`, generational mailbox tickets, supervisor CONTROL notices,
   ActorGroup capabilities, tenant quotas, actor pipelines, and supervised
   shutdown against independently executed Java and LLVM guest fixtures.
5. Enforce tenant security at process/Wasm/OS boundaries; guard pages alone
   do not prevent hostile native code from reading another actor's memory.
6. Do not claim source-actor, self-hosting, cross-backend or release parity
   without exact-head native guest runs, negative controls, artifact hashes,
   workflows/jobs with nonzero executed steps, and independent review.

**Runner/privacy:** this PR does not copy private source to another GitHub
organization or authorize carrier mirroring. Source-owned testing is required;
carrier execution additionally requires independent approved export policy.

The cooperative scheduler adds same-carrier resumable host tasks and charges physical stack/heap bytes to the existing private process-wide ledger. See [scheduler contract](ACTOR_COOPERATIVE_SCHEDULER_V1.md). This does not establish compiled actor or tenant isolation.

The new regression executes 100,000 full-heap reuse cycles, fragmented allocation, 1,024 simultaneous slot limits, generation fencing and complete heap zeroing.

## Scoped aggregate reservations (host profile)

The native stack domain and cooperative scheduler optionally take a caller-owned `ActorMemoryAggregateBudgetV1` that must outlive all users. Stack mapping bytes (rounded usable stack plus two guard pages) and heap payload bytes are reserved against the process ledger and the distinct scope ledger before allocation; passing the process ledger itself charges it only once. Scope admission failure refunds the process reservation. Parking, cancellation requests and unwind preserve charges until the domain has released its storage. This measures these mapped/payload resources, not mailbox, host metadata, allocator overhead or arbitrary native stack depth. It is not a compiled source-actor or cross-architecture guarantee.
