# Hosted counter programs

Use the exact selectors `atto.std/sharded_counter` and
`atto.core/counter_math`. The [shared source and contract](https://github.com/atto-lang/atto-common-source/blob/117434497c7410db6d7dd420029e76ea0de691b3/docs/SHARDED_COUNTER.md)
define the Atto API, admission limits and concurrency semantics.
The build verifies the embedded module and frontend bytes. Local guest files
cannot replace either module.

Use `new_u64(width)` or `automatic_u64()` for a `ShardedCounter<u64>`.
Call `counter.add(1u64)` with a typed delta and `value_u64(counter)` to
read the unsigned sum. The [guest test](../fixtures/sharded-counter/u64.atto) covers wraparound
and concurrent updates while shrinking.

The normal Forge `run` command interprets the checked register program.
It calls the shared C++20 atomic storage through a small host interface.
Native Unix builds enable this frontend automatically with Rust 1.88 or
newer. CMake invokes rustc directly with no Cargo dependencies. Set
`ATTO_FORGE_HOSTED_COUNTER=OFF` to retain the C++-only scalar build and
its existing import denial.

```sh
cmake -S . -B build -DATTO_FORGE_HOSTED_COUNTER=ON -DBUILD_TESTING=ON
cmake --build build --target oresforge atto_sharded_counter_test
build/oresforge run fixtures/sharded-counter/tasks.atto
ctest --test-dir build -R '^(forge_counter_guest|sharded_counter_host)$' --output-on-failure
```

The task program prints `0|8042|3.75`. The shared CLI tests also execute
unsigned wraparound, invalid widths, task failures and concurrent resizing.
`check` and `ir` never execute the guest. The bounded hosted profile accepts
a public main and up to 32 CPU tasks, each capturing one immutable handle.
An automatic counter uses one slot per configured worker plus the root.
Set `ATTO_COUNTER_WORKERS` from 1 through 32 before running the process.
The pool size stays fixed within a run. Explicit counter resizing remains
available while workers execute. Read after awaiting all tasks for the final
total. During writes a read can combine samples from different instants.

This profile does not admit general library graphs, tenant execution or
ahead-of-time object emission.
