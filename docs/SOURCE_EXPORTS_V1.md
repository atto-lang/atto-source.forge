# Current-main reconciliation status (2026-12-09)

PR #101 had diverged from main by 3,988 commits. This merge retains current main's parser, namespace and runtime-entry admission restrictions, and all current IR cooperation hooks and CMake targets. The only newly integrated source metadata is an explicit root ordinary scalar main export already admitted by main; existing namespaced syntax retains its existing behavior without fabricated root metadata. No source export grants a native symbol or runtime entry. The standalone resolver and tenant-owned budget remain host references, not production scheduler integration.

The broader original export parser, implicit pub metadata, alias/group/scoped exports, general source identity and runtime-entry export tests are intentionally deferred rather than overriding current main's narrower admission. Original implementation and tests remain in the first parent 6dfa7aba194ce4e18506711442eaccc746ddf4b6. The original tests/export_semantics_v1.cpp is retained byte-for-byte as a pending broader contract, NOT registered as a passing test. The new restricted compiler test and original two host suites are registered; no exact-head C++ test execution yet. Program equality includes metadata; normal IR validation retains all previous checks. This is partial semantic integration and must remain draft until qualification. No guest parity claim.

The abstract formal/export-admission-reconciliation.smt2 executed locally with Z3 4.13.3.0: 4 UNSAT, 2 SAT; Git blob 523e8c47cf26421c2b2a82ec78c293409589ee10. It models root/non-runtime/explicit/parsed gating only, not actual parser or native execution.

The following original proposal remains a historical target, not a statement of current executable support.

# Forge source exports v1 — reconciled with cooperation v1

This is the compiler half of the **combined** Forge contradiction-reconciliation PR.
The cooperation half is documented in TENANT_COOPERATION_BUDGET_V1.md.

## Resolved contradiction

Legacy Forge [#105](https://github.com/ores-truffle-oreslang/oreslang-source.forge/pull/105)
made duplicate identical bindings idempotent; legacy
[#278](https://github.com/ores-truffle-oreslang/oreslang-source.forge/pull/278)
rejected every duplicated name in direct IR. The authoritative
[common-source #156](https://github.com/ores-truffle-oreslang/oreslang-common-source/pull/156)
revision 'explicit-exports-v1.2026-10-26.5' makes exact duplicate bindings,
including redundant implicit pub, **idempotent**. Atto spec
[atto-spec #9](https://github.com/atto-lang/atto-spec/pull/9) specifies
order-independent export pub and package scopes; atto-spec #68 covers
the broader namespace/module future target.

## Stage-0 Forge compiler implementation

- Resolve exports **after** all local scalar function declarations, allowing
  forward/trailing, grouped, alias, typed and untyped export spelling.
- Supported local declaration family: fnc with i64-only signatures and no
  overloads. Supported scopes: file, pkg, public, including pub[file]
  and pub[pkg] local visibility declarations.
- Equivalent bindings collapse to a single binding; implicit pub takes
  precedence as canonical origin. Alias/name collision, scope conflict,
  explicit-private disclosure, unknown target, mismatched kind, malformed
  group and invalid export syntax fail closed with EXPORT_* diagnostics.
- No export can bypass source parser validation to change emitted scalar IR
  instructions or native x86-64/AArch64 assembly symbols. The internal
  Program::source_export_bindings array is *descriptive* source-interface
  metadata, never a security capability or a native loader export list.
- Directly constructed IR is checked for malformed and duplicated metadata.
  Real source declarations are still the authority for semantic resolution.

## Explicitly unsupported

Module/package import linking, multi-file namespaces, classes, actors,
Symbols, structural types, generics, routine overload families, recursive
type leakage, typed signatures beyond i64 and full semantic ABI hashing
remain unavailable in stage-0 Forge. Re-export syntax and implicit native
symbol export remain forbidden. A host-only metadata table is not a claim
of end-to-end package visibility or linker parity.

## Verification gate

export_semantics_v1_test compiles and exercises the repository's real
compiler/frontend.cpp, compiler/ir.cpp and codegen/native.cpp, not
a separate source-free parser model. It runs positive/negative tests and
compares IR plus native x86-64/AArch64 assembly with baseline to ensure
source export aliases never affect runtime code generation.

tenant_cooperation_budget_v1_test separately exercises the tenant-owned
host budget, phase persistence, short-dispatch evasion and replay defenses.

Both tests are registered in the root CMakeLists.txt for GCC/Clang
sanitizer builds. Record exact-head *executed* CTest and compiled guests
separately. Empty steps and no workflow runs are **NOT_EXECUTED**,
never a pass. Do not merge or claim full compiler/guest conformance until
all applicable material gates and independent reviews are satisfied.


## Security hardening, 2026-11-20

An adversarial native test demonstrated that the original metadata validator
accepted an invalid `SourceExportScope` enum value. The updated resolver
now validates every scope and origin enum, rejects forged implicit-`pub`
aliases, rejects contradictory explicit-private/public declarations, and
bounds external names to the declared 256-byte source identifier limit.

`tests/export_resolution_adversarial_v1.cpp` is a registered native CTest
target with 300 deterministic export-order permutations, invalid enum and
identity tests, duplicate and collision rejection, and 1024/1025 declaration
admission boundaries. The compiler-backed `export_semantics_v1_test` also
contains invalid-scope/origin direct-IR verification tests. The latter
is not counted as passed until executed with the actual compiler sources.

Local independently executed *component-only* CMake/CTest matrix using
SHA-matched Git blobs: GCC 14.2 / Clang 17, Release optimized and ASan/UBSan
(O1), two CTests in each configuration, **8/8 PASS**. This does *not*
substitute for full-source exact-head CI, compiled guest tests, or
authenticating external package visibility.
