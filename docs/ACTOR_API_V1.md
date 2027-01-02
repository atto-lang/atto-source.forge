# Native serial request and reply

This opt-in Forge profile compiles one serial actor and a straight-line
`pub susp fnc main() -> int` to a native C++20 executable. The source reader
and tokenizer are shared with the scalar actor compiler. The original
stage-0 and supervised profiles retain their previous admission rules.

```sh
build=$(mktemp -d)
sh verification/build_actor_api_v1.sh "$build"
sh verification/compile_actor_api_v1.sh "$build/forge-actor-api" input.atto "$build/guest"
"$build/guest"
```

The executable prints the signed integer result and exits with its low
eight bits. Run `sh verification/actor_api_v1_test.sh` for the runtime and
compiler regressions, optionally passing the path to the shared
`atto-platform-conformance/fixtures/actor-api-v1` directory. The local suite
also runs under the experimental stage-0 native CTest option.

## Execution contract

- Entry awaits a single spawn. `ActorSpawnQuotaGate` reserves one private
  field, the logical frame arena, FIFO payload storage, completion records
  and mailbox slots before allocation. Initialization and every receive
  have distinct leases. The host checks for zero outstanding charge after
  normal teardown and exceptions. This accounting excludes host allocator
  overhead, C++ stack frames and native process memory.
- An integer sink handles `ActorMail<int>` and supports `try_send_result`.
  A typed actor receives one named immutable `UnaryRequest<int>` class with
  one integer field. Its handler replies with a checked integer expression.
  Both `ask` and `request` enqueue into the actual `ScalarActor` FIFO.
- A single carrier pumps FIFO turns while awaiting a ticket or draining
  after stop. Completion slots retain each committed reply even when a
  later ticket is awaited first. Source bindings can await a ticket once.
  A handler arithmetic overflow retires the actor and fails pending work.
- `timeout_ms` must be named. Zero or an out-of-range value fails before
  enqueue. For 1 through 2147483647 the host checks elapsed monotonic time
  at reply commit, including queueing. It cannot preempt a running turn.
- Admission returns the zero-based accepted sequence. Errors distinguish
  full, sealed, terminated and quota. `stop!` seals admission. Awaiting
  `get_done()` after stop drains previously accepted work. Normal early
  returns also seal and drain before resources are released.

## Bounds

The profile accepts up to 16384 source bytes, 256 mail operations and
16 terms per integer expression. Mailboxes default to 64 slots. A declared
mailbox requires literal capacity 1 through 1024 and `overflow: #reject`.
The operation budget remains in force for larger mailboxes. The actor
receives one callback fuel unit for startup and one per possible operation.

There is no multi-carrier scheduling, parallel guest execution, durable
state, migration, cancellation or general-purpose suspension in this profile.
