> **AI agent instructions (organization-wide):** Before working on code, issues, or pull requests, read and follow the [organization `AGENTS.md`](https://github.com/atto-lang/.github/blob/main/AGENTS.md), including its **merge-first stealth-development policy**. Honor any repository-local `AGENTS.md`, explicit holds, and GitHub-enforced rules.

# atto-source.forge

## Guest execution requirements

[Atto execution policy](https://github.com/atto-lang/atto-spec/pull/951) requires **full guest AOT** even during development and debugging. OresVM dispatches compiled entries. No Atto interpreter, first-use compilation or fallback is permitted. Reject unsupported paths before emitting executable code.

JIT may only optimize existing compiled paths or instrument authorized side effects such as logs and traces. Sealed images forbid both forms of JIT. Test the same artifact with JIT disabled first. Compare results, errors, application effects and cleanup after enabling and removing optional probes. Qualify guest and process zero-GC separately.

**Dependency linkage and call dispatch are independent.** Static linkage includes a dependency in the image. Dynamic linkage binds an authenticated, ABI-compatible precompiled module before its initializers run. Either can use a fixed call target or select among admitted compiled targets at runtime. For example, a shared library can export one fixed function, and a static executable can use a vtable. Mixed linkage chooses per dependency. Sealed builds require static guest linkage but still permit closed dynamic dispatch. Neither choice authorizes runtime compilation or live rebinding. Only actors may upgrade under the separate generation protocol. See [package linkage](https://github.com/atto-lang/atto-spec/blob/main/language/package-linkage-profiles-v1.md).

Compare the linked guest against optional optimizations under identical inputs. On a guard miss resume compiled code without replaying an effect. JIT-only experiments cannot qualify.


Independent AttoLang execution engine targeting full guest AOT with optional optimization and instrumentation.

## Native backend design role

**Intelligent native engine — Forge.** Motto: “Let Atto handle it.” Forge is the automation-first production backend: prioritize developer productivity and let the compiler and runtime choose efficient resource policies within declared limits.

Adaptive actor-local arena selection, bounded mailbox tuning, scheduling and placement heuristics, collection representation, semantics-preserving batching, and optional profile-guided specialization are design priorities. Prefer automatic defaults in core/alloc/std-lib with explicit overrides, observable decisions and bounded resource use.

Cranelift is the rapid-compilation/lightweight execution backend; LLVM is the precision and predictable-resource backend. See [Forge](https://github.com/atto-lang/atto-source.forge), [Cranelift](https://github.com/atto-lang/atto-source.cranelift), and [LLVM](https://github.com/atto-lang/atto-source.llvm).

### Shared contracts and profile boundaries

- One language: [atto-spec](https://github.com/atto-lang/atto-spec) defines observable semantics; portable core, alloc and std-lib APIs remain shared through [atto-common-source](https://github.com/atto-lang/atto-common-source). Backend selection must not silently change ownership, actor isolation, message ordering, error behavior or permission enforcement.
- Runtime policy and backend are separate axes. Defaults may vary, but explicit constraints must be honored or rejected with a diagnostic; unsupported capabilities must be reported, not emulated silently. Profile names and capabilities belong in [atto-target-profiles](https://github.com/atto-lang/atto-target-profiles).
- Automatic resource decisions must remain within explicit budgets and preserve cancellation, backpressure, lifecycle and exactly-once cleanup. Zero guest tracing-GC and process zero-GC are different claims. Sealed full guest AOT forbids runtime source compilation and silent interpreter/JIT fallback; see the [controlled dynamism policy](https://github.com/atto-lang/.github/blob/main/docs/AOT_ZERO_GC_DYNAMISM_POLICY.md).
- **Verification priorities:** Prove that adaptive policies refine the shared abstract actor/mailbox/ownership contracts, preserve ordering and backpressure, respect quotas and do not introduce hidden fallback. Compare JIT and AOT guest results wherever both are supported.
- Require exact-head positive and negative guest receipts, named toolchains and targets, nonzero executed steps, and separately identified host/model tests. A bounded model check is not an unbounded implementation proof.

**Roadmap, not current feature support:** these priorities describe the intended architecture, not implemented APIs, measured performance rankings, or certified parity. The existing implementation and evidence sections below remain authoritative about present scope.

## Naming and specification migration

This is the canonical [AttoLang backend repository](https://github.com/atto-lang/atto-source.forge). Use `.atto` for portable AttoLang source and update local remotes to `https://github.com/atto-lang/atto-source.forge.git`; do not use historical repository links or naming in new examples.

AttoLang (formerly Oreslang / ores-lang) uses `atto` as the canonical developer CLI and `attoc` as the compiler CLI where implemented. These are naming targets, not a claim that this backend installs both commands. Preserve historical executable, fixture and ABI identifiers until compatible replacements are independently tested. Record exact source head, actual executable names, help/version support, valid and invalid `.atto` inputs, and alias equivalence before certifying CLI parity.

- **Normative grammar and semantics:** [atto-spec](https://github.com/atto-lang/atto-spec). Check the current versioned contracts for ownership operations (`borrow!`, `take!`, `share!`, `copy!`, `copy!!`), implicit argument borrowing, `lt!` binders, `eq`/`neq` value equality, `susp` effects and file/module `define const`. These are *specification targets*, not claims of executable support in this backend.
- **Positive and negative guest execution evidence:** [atto-platform-conformance](https://github.com/atto-lang/atto-platform-conformance) and [the compiler parity harness](https://github.com/atto-lang/atto-platform-conformance/tree/main/harness/compiler-parity). Report `passed`, `failed`, `unsupported` or `not executed`, and pin exact compiler, source tree, target and toolchain.
- **Portable shared sources and target constraints:** [atto-common-source](https://github.com/atto-lang/atto-common-source) and [atto-target-profiles](https://github.com/atto-lang/atto-target-profiles). Keep backend-specific gaps explicit, and do not infer guest parity from host tests or zero-step CI runs.

### Scalar project check

Run `oresforge run-project-scalar-v1 ./package +/main.atto` to interpret a
two-file scalar program through Forge's checked IR. The selected package
must contain a version 1 `.ores.pkg.toml` manifest. Paths beginning with
`+/` use the configured project root. Paths beginning with `./` or `../`
resolve relative to the importing file within that root.

The entry must begin with one declaration such as
`import fnc answer from './lib/answer';`. The selected file must define
just that public scalar function. An omitted suffix inherits the importer's
`.atto` or `.ores` suffix. An explicit suffix selects that file. Missing
canonical files fail even when a legacy sibling exists. Ordinary single-file
commands still reject imports. This profile does not support nested imports,
module initialization, native linking or general package graphs.

## Scope

This repository is the AttoLang ecosystem home for:

- Independent runtime semantics, JIT/AOT compilation experiments, actors, and backend conformance.
- Compatibility with the [canonical language specification](https://github.com/atto-lang/atto-spec) where applicable.
- Evidence-based tests, benchmark results, and cross-backend conformance reporting.

## Architecture and compatibility

AttoLang is designed around actors, explicit ownership, and portable concurrency semantics. Backend-specific optimizations must not silently change the shared language contract. Runtime capabilities, target restrictions, and unsupported features should be documented explicitly.

## Building and testing

Consult the checked-in source tree and CI workflows for verified commands and supported targets. Add target-specific build instructions and exact-head execution results as they become available; do not treat a passing host-unit test as proof of guest-language conformance.

## Project status

This README describes the repository's intended responsibilities. Feature support and release readiness must be established from implementation, tests, and CI evidence rather than this description alone.

## Related repositories

- [AttoLang organization](https://github.com/atto-lang)
- [Language specification](https://github.com/atto-lang/atto-spec)
- [Platform conformance](https://github.com/atto-lang/atto-platform-conformance)
- [Commercial infrastructure](https://github.com/atto-co)

## Checked i64 native primitive (preview)

`include/atto/checked_i64.hpp` provides portable C++20 `checked_add`, `checked_sub`, and `checked_mul` returning `std::optional<int64_t>` on overflow, without signed-overflow UB or heap allocation. The unsigned-magnitude multiplication path handles `INT64_MIN * -1` explicitly.

Build the independent primitive tests with `cmake -S . -B build -DATTO_FORGE_SANITIZERS=ON && cmake --build build && ctest --test-dir build --output-on-failure`. CI exercises GCC and Clang with ASan/UBSan. These are native library tests only: no Forge compiler, actor runtime, AOT code emission, or Atto guest execution has been implemented or verified by this PR.

## Repository ownership and contribution routing

See [shared standard-library adoption](docs/SHARED_STDLIB_ADOPTION.md) for source ownership, pinned integration and this backend’s rollout.

**Belongs here:** Independent Forge execution backend, native code generation, runtime ABI, actor/scheduler integration, AOT/JIT experiments and backend conformance receipts.

**Belongs elsewhere:** Other backends' source and canonical language definitions belong in atto-source.* and atto-spec; common contracts belong in atto-common-source.

**Security and portability boundary:** Target-specific JIT is optional and governed; isolate untrusted tenant capabilities, bound heap/stack/fuel and distinguish emitted native machine code from executed AttoLang guests.

AttoLang is the canonical project identity. Use `.atto` source, `atto-*` package and repository names, and the active AttoLang CLI contract for current documentation. Do not duplicate normative semantics from [atto-spec](https://github.com/atto-lang/atto-spec).

**Evidence gate:** record exact compiler/runtime head and tree, target/toolchain, nonzero executed steps, positive and negative guest results, and explicit passed/failed/unsupported/not-executed states. Host-only CI and `steps=[]` do not establish guest support. README scope is not a feature-completeness claim.

## Native ownership host-reference model (preview)

The header-only C++20 include/atto/ownership_v1.hpp provides a native
ownership model with **concrete** data-structure behavior, not a parsed Atto
compiler or generated guest bytecode:

- UniqueGraph performs bounded whole-graph validation, iterative cycle
  traversal, duplicate/missing-node rejection and value-allocated deep copy
  preserving internal topology while allocating independent nested buffers.
- Consuming freeze publishes an immutable graph with unique owner authority.
  Shared readers only obtain const graph views. Weak handles perform atomic
  shared_ptr lifetime claims plus domain/generation and retirement checks.
- Pinned<T> keeps its heap pointee at a stable address across handle and
  thread moves; OwnedResource<T>::drop_now() uses unique ownership and RAII
  to release exactly once. The source borrow checker still owns loan rules.

The tests/ownership_v1.cpp binary verifies native cycles, copy independence,
unsafe graph rejection, weak-upgrade/retire races, stale generation, frozen
owner move replacement, pinned address stability and double-release safety.

The audited native host API now rejects *nested* pointer-bearing read
snapshots (not just raw pointers), constructs pinned pointees in place rather
than moving a previously constructed potentially self-referential object,
and requires noexcept destruction for explicit drop. Snapshot callbacks
are fail-closed for nondefault vector allocators (including pmr vectors)
because their backing resource lifetime cannot be certified. Host callback bodies
remain trusted C++ code; this API does not sandbox arbitrary pointer capture.

The tests/ownership_stress_v1.cpp binary adds deterministic cyclic graph
cases at exact node/edge/byte budget boundaries, independent clone mutation,
32 rounds of 4-thread weak upgrade/retire races, and compile-time rejection
checks for unsafe snapshots and movable self-referential pin inputs.

Exact locally executed Git blob identities:
- include/atto/ownership_v1.hpp: 0050651637e265a6e660af77f302e6a9f955e3e8
- tests/ownership_v1.cpp: 5b77e09cec211164276cf46c89a1382c7f33465c
- tests/ownership_stress_v1.cpp: c8bae893835b05f211274e0cb2ecfabb74b77a45

All four native combinations passed locally: GCC and Clang, each running
both executables under -std=c++20 -O1 -g -Wall -Wextra -Werror -pedantic
-fsanitize=address,undefined -fno-omit-frame-pointer -pthread;
ASAN_OPTIONS=detect_leaks=1. Tests are assertions compiled without NDEBUG,
including Release CMake builds. The GitHub Actions runner failure is separate
and must not be reported as passing CI.

This establishes **native host-model behavior only**, not Forge guest IR lowering, actor memory isolation, or executed AttoLang syntax. Related frontend/spec/conformance branches
are in atto-source.rs#344, atto-borrow-checker.rs#43, atto-spec#92,
and atto-platform-conformance#76.

## Restricted native scalar compiled guest (stage 0)

The `forge_scalar` AOT emitter accepts nested and fallthrough
`using telemetry.span("checkout") as span { ... }` scopes around a scalar
return. Operation names use 1–256 printable ASCII bytes without quote or
backslash escapes. Link scoped guests with a hosted provider of
`ores_native_telemetry_span_begin` and `ores_native_telemetry_span_end` (historical Oreslang ABI symbols retained for AttoLang compatibility; do not rename without verified provider and consumer migration).
Generated lexical guards close active scopes on normal return and checked
arithmetic failure. The hosted provider controls recording.

Build CMake and invoke `build/forge_scalar fixtures/scalar-v1/arithmetic.atto -o /tmp/atto-scalar.cpp`,
then compile generated native C++ with `c++ -std=c++20 -I include /tmp/atto-scalar.cpp -o /tmp/atto-scalar`.
The actual guest binary prints `34`. Signed overflow emits `E_OVERFLOW` and exits 70;
division by zero emits `E_DIVZERO` and exits 71.

Whole-number division is `Integer.div_trunc(a, b)`. `/` on two integers gives a
`double`, which Forge cannot return yet, so every Forge frontend refuses it with
`E_INT_DIVISION` instead of truncating. Quantities with units still accept `/`.
`forge_functional` and the stage-0 `oresforge` scalar frontend have no
whole-number division and refuse `Integer.div_trunc` with
`E_INT_DIV_TRUNC_UNSUPPORTED`.

A conversion between `int` and `i32` is always written. `forge_scalar` accepts
`value as i32` and `value as int`, and refuses an unwritten conversion with
`E_IMPLICIT_NARROWING` or `E_IMPLICIT_WIDENING`, even when the value is known to
fit. A value that does not fit emits `E_I32_OVERFLOW` and exits 74. A literal that
fits needs no conversion. `as?` is not supported yet.
The C++ frontend and test harness contain no Python. The CMake integration test
compiles and executes four source fixtures on GCC and Clang and denies malformed
or over-budget sources without modifying existing user-selected output files or creating new artifacts.

Scope: one scalar main function with literals, parentheses, unary arithmetic
and checked i64 operators. This is not a general Forge JIT/AOT compiler, actor
runtime, library/package system or cross-backend parity proof.

Restricted scalar arithmetic additionally supports signed bitwise `&`, `|`, `^`, and unary `~`, with precedence `~` > multiplicative > additive > `&` > `^` > `|`. Bit patterns are preserved via C++20 `std::bit_cast` rather than implementation-defined signed casts.

Restricted scalar shift syntax: `<<<` bitwise left, `>>>` zero-fill right, `ashr` sign-preserving right, with signed shift counts masked to low six bits. `<<` and `>>` are reserved for channel operations. The shift tier is left associative and between addition and bitwise AND.

Restricted decimal scalar literals permit leading zeros in the signed `INT64_MIN` representation (e.g. `-0009223372036854775808`); this passes the same bounded decimal validator as other integers. Out-of-range positive or negative literals are rejected.

The native Forge tests compile and execute an additional 29-case `.atto` scalar conformance corpus, including signed arithmetic, bitwise precedence, masked shifts, INT64_MIN, overflow and division-by-zero exits. When `ATTO_FORGE_SANITIZERS=ON`, **generated guest binaries** themselves are built under ASan/UBSan, as well as the Forge frontend. This validates only the restricted stage-0 compiled scalar subset, not the full Forge JIT/AOT or actor runtime.

The native Forge CLI reports sanitized parse codes (`E_PARSE_LEXICAL`, `E_OWNERSHIP_BANG_UNSUPPORTED`, `E_PARSE_SYNTAX`, `E_PARSE_RANGE`, `E_PARSE_DEPTH`, `E_PARSE_NODES`, `E_POINTER_PROFILE`) with source byte offsets, without echoing source text. Invalid source exits 2 without modifying preexisting output files or creating a new artifact. Unlowered ownership bangs fail explicitly, while the separately checked bounded local pointer profile admits its constrained `ref!`/`deref!`/`unref!` operations.

Restricted Forge CLI output-path preflight rejects symlinked ancestor directories, symlinked output files, and preexisting staging paths, including dangling symlinks; it also requires destination parent directories to exist. This is not a proof against adversarial concurrent filesystem races: production sandboxing must use OS-level capabilities and descriptor-relative atomic publication.

Native GCC/Clang checked-i64 primitives are additionally validated against independent compiler `__builtin_*_overflow` oracles across boundary pairs and 100,000 reproducible high-entropy signed pairs, plus near-zero divisors and extreme values. This host primitive oracle complements but does not replace actual compiled `.atto` guest testing or cross-backend evidence.

A separate executed native scalar reproducibility suite compiles 48 deterministic signed-expression `.atto` fixtures twice each to separate output filenames, hashes both emitted C++ files for byte equality, verifies source paths are absent, then compiles and runs each guest with ASan/UBSan under GCC and Clang and compares output to a separately evaluated CMake integer oracle. This is independent of full Forge JIT/AOT or actor parity.

Restricted scalar `.atto` source accepts `//` line comments and nested `/* ... */` block comments between tokens, bounded to 128 open comment levels (129 is rejected), matching the canonical AttoLang lexical limit. Unterminated block comments fail lexically at the opening byte offset. Comments are entirely inert, including ownership-looking text, and do not count against the 256-token limit; the 16 KiB source limit remains enforced. Native guest execution of the full integration suite still requires exact-head CI evidence.

The restricted native `.atto` scalar frontend accepts equivalent `int` return-signature variants: `fnc main(): int { ... }`, `fnc main() -> int { ... }`, `fnc main(): int -> { ... }`, `fnc int <- main() { ... }`, and `int <- main() { ... }`. Other return types remain outside this scalar slice. All variants compile and execute as native guests.

For restricted scalar parsing, the 24-level nesting budget measures actual parenthesis and unary nesting, not transparent calls between precedence parsing tiers. Exactly 24 nested parentheses or unary bitwise NOT operations are accepted; 25 are rejected with E_PARSE_DEPTH. Flat arithmetic chains remain limited by the independent 128-node AST budget.

For tooling and CI, `forge_scalar --check path/to/file.atto` performs bounded lexical/AST admission without creating or deleting output files; returns 0 on supported scalar source or 2 with sanitized diagnostics. This is not a full language type checker.

For the restricted integer-only scalar frontend, all expressions have the i64 result type; `infer` return annotations are therefore accepted in the same colon, arrow, block-arrow, and prefix signatures as `int` and lower to the same native i64 implementation. This is not general language-wide type inference: strings, booleans, effects, and noninteger functions remain unsupported.

<!-- shared-stdlib:begin -->
## Shared core, alloc and std source

Portable library code for this compiler is maintained once in
[atto-lang/atto-common-source/stdlib](https://github.com/atto-lang/atto-common-source/tree/main/stdlib)
and shared by every `atto-source.*` compiler. The target is that 50–80% of this
repository's `core`, `alloc` and `std` code comes from there
([plan](https://github.com/atto-lang/atto-common-source/blob/main/docs/STDLIB_SHARING_PLAN_V1.md)).

* **Write new portable library code in atto-common-source, not here.** That covers
  algorithms, data structures, policies, codecs and checked arithmetic written in Atto.
  This repository keeps only compiler-specific code: compiler primitive bindings,
  runtime adapters, backend-only exports (an `extension`) and workarounds for a
  language feature this compiler lacks (a `variant_reason` naming the feature).
* **Files listed in [`vendor/atto-stdlib/lock.json`](vendor/atto-stdlib/lock.json) are
  pinned copies.** Fix them in atto-common-source, then update the pin. CI rejects
  local edits to them.
* Before adding a library file, check whether atto-common-source already has it.
  Never copy a library file from another compiler. Move it to atto-common-source instead.

```sh
T=../atto-common-source/tools/atto-stdlib/Cargo.toml
cargo run -q --manifest-path "$T" -- --compiler . sync --upstream ../atto-common-source --revision <common-commit>
cargo run -q --manifest-path "$T" -- --compiler . check --upstream ../atto-common-source
cargo run -q --manifest-path "$T" -- --compiler . ratio --list 20   # shared fraction and largest local files
```

Pinned at atto-common-source `f3a44e2a`: 38 shared units, 63.7% of library code lines.
For extensions, variants and the lock format, see
[shared core, alloc and std source](https://github.com/atto-lang/atto-common-source/blob/main/docs/SHARED_STDLIB.md).
<!-- shared-stdlib:end -->
