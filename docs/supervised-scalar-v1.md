# Supervised one-shot actor profile

Run `sh verification/supervised_scalar_test.sh` from the repository root.
For differential testing, pass the path to the shared lifecycle `check.sh`
as its first argument. The runner builds an opt-in emitter, the actor host
and the C heap in a private temporary directory. Each admitted source emits
C++ and links a separate native executable. No Atto source text is evaluated
by a shell or interpolated into a C++ identifier.

The grammar accepts one actor type, one checked signed 64-bit addition,
and one or two distinct children of the trusted host-provided `workers`.
The message body sends its result and ends. In a pair, only the first
reply may be forwarded to the second child. Each spawn explicitly selects
`under workers` or `with { supervisor = workers; }`. Awaited operations
are statically ordered. The host drives each turn synchronously. The
serial and ordinary declarations have the same one-message bound, so this
profile observes mode selection without testing parallel dispatch.

Each child owns an independent ScalarActor, one protected i64 field holding
its addend, one mailbox payload and one logical frame arena. Because the
actor ends after a single delivery, the generated checked field update is
equivalent to adding the literal to the message. Initializer and receive
callbacks consume separate fuel units. A shared ActorSpawnQuotaGate charges
8 field bytes, 65,536 logical frame bytes, 8 payload bytes and one slot per
actor. These are logical budgets and exclude allocator overhead. Child
destruction precedes quota refund even when startup or a later turn fails.

A trace becomes visible only after successful completion and a zero ledger.
The host does not publish partial output on overflow. This is a local,
trusted profile. It does not provide general asynchronous awaits, dynamic
supervisor discovery, worker scheduling, durable recovery or live migration.

## Serial counter extension

The opt-in supervised emitter also accepts the closed program shape in
`verification/supervised_counter.atto`. One serial child keeps the same
protected field and permit across 1–64 send, await and write rounds.
The initializer and each admitted handler consume one unit of lifetime
fuel. The compiler checks nonnegative i64 literals and all cumulative
sums before emitting any C++. The native callback independently checks
each addition while holding an exclusive heap loan. A repeated send
is legal only after consuming the previous reply. The parent issues
`stop` before observing completion. The supervised source limit is
16 KiB. Other scalar entry points retain their 8 KiB limit.

Unlike the one-shot profile, counter outputs are flushed per turn.
A later I/O failure can leave a visible prefix. Failure unwinds the
child and checks the ledger without reporting done. Neither the heap
nor the output is durable. Send and receive never overlap in this test.
Pass the lifecycle and serial counter suite paths as consecutive arguments
to `sh verification/supervised_scalar_test.sh` to run both.
