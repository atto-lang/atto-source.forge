# Shared standard-library adoption

Portable implementations belong in [atto-common-source/stdlib](https://github.com/atto-lang/atto-common-source/tree/main/stdlib).
The [shared-source guide](https://github.com/atto-lang/atto-common-source/blob/8e8b77f53b81b9bf45cd339c8822b196af4a34c1/docs/SHARED_STDLIB.md) sets a 50% floor and approximately
80% target per applicable layer. Keep runtime bindings and target-specific
source in this repository. See the [fleet audit](https://github.com/atto-lang/atto-common-source/blob/8e8b77f53b81b9bf45cd339c8822b196af4a34c1/docs/STDLIB_OWNERSHIP_AUDIT.md) and
[rollout tracker](https://github.com/atto-lang/atto-common-source/issues/327).

## First adoption

1. Adopt the comparison source through the normal Forge native compiler path once it can link a compiler-owned `core/cmp` module. Preserve additional local exports through an extension where the target supports them. Record actual AOT guest results and any separate JIT results.
2. Use the native guest harness pattern under `tests/`. Start with signed i64 comparison, inclusive bounds and freestanding import rejection. Keep C++ ABI dispatch, scheduler and actor memory enforcement local. For relational sources already pinned by test harnesses, audit production registry use before counting adoption.
3. Keep the compiler’s normal build and packaging in the test path. Record
   the compiler commit and tree, source pin and assembled digest, target
   profile and executed positive and negative guest results.

## CI

The [ownership workflow](../.github/workflows/shared-stdlib-ownership.yml)
reports source share from the committed tree. Shared credit requires a source
lock verified against common-source Git history. An extension adds local
bytes and a full variant earns zero shared bytes. The workflow result is
source-provenance evidence. Guest and artifact results come from their
respective compiler workflows.

This first check reports the baseline. Require the lock with the first
production unit and apply the 50% floor after qualifying each layer.
