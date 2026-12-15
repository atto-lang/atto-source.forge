# Bounded List pattern profile

The explicit `forge_scalar --list-pattern-v1 source.atto -o generated.cpp` profile
and `forge_scalar --check --list-pattern-v1 source.atto` accept a closed immutable
List<int> literal, one bounded pattern arm, one wildcard fallback, checked i64
addition and scalar guard predicates. It does not change default, strict or
durable compiler routing. The native generated C++ uses a bounded array.

This is not general List, std.pattern, actor heap, Unicode, ownership, or guest
ABI support. Host reference and bounded SMT checks are separate from native
guest execution. The eleven source fixtures are pinned to Rust #415; the
manifest records their byte identities and expected process results.

Verify CTest targets typed_pattern_fragment_test, list_pattern_frontend_test,
list_pattern_candidate_shared_guests, and list_pattern_cli_shared_guests.
The formal scripts/models are finite-domain checks, not a verified translation
of the source parser or emitted code.

## Counted scalar parity candidate

Bounded `...(N of int)`, `...(N of is int)`, `...(N of _)`, integer literal segments, and comma-separated counted groups expand into the existing fixed-width atom representation. Zero counts still validate their operands. Repeated binders, nested repetitions, counts beyond the 16-fixed-atom profile remain rejected. Eleven matching Rust #974 source cases are exercised through isolated and explicit CLI native C++ guests; no general collection or default CLI support is implied.

## Interior-rest candidate

Multiple separated rests use guest-native fixed-size suffix-feasibility arrays (at most 19 by 33 Boolean cells) and at most 16 fixed-position slots. Reconstruction chooses the earliest feasible split at each rest; a failed guard cannot retry. Checked arithmetic, exact source admission and explicit CLI routing remain unchanged. The native harness tests 124 input/pattern combinations per isolated or production lane against independent ordered recursion; execution evidence is pending.

## Fixed-width integer Tuple candidate

The same explicit opt-in profile recognizes an immutable local `Tuple<int,...>` literal with `on Tuple.of(...)` matching. The declared arity must equal the literal arity, and singleton literals require a comma. The pattern uses exact width, immutable captures and counted groups but never unbounded rests. This is an internal bounded scalar representation, not a general Tuple ABI; default CLI routing, heterogeneous/nested tuple support and ordinary construction are unchanged. Nine Rust #976 parity cases and five CLI denial cases are planned for native execution.

## Heterogeneous scalar tuple candidate

The opt-in exact-width tuple profile also supports `int` and `bool` slots, typed captures and strict literal/type patterns. Declared slot types determine generated native scalar local types; no collection array is emitted for tuple matching. Boolean guards require same-type equality/inequality; integer result arms cannot consume Boolean captures. Eleven guest cases match the Rust #995 candidate corpus. No general heterogeneous ABI or allocation guarantee is asserted. Native qualification pending.

## Exact native mainline receipt (2026-12-15)

GCC production and isolated native lanes passed at compiler commit
`24d2f0f77b8849e5f42a77a3fa2f60a09c7c237e`, tree
`0bebc7ffff93dc56e3f42b75dfd018348327a5b4`:
[alternate CI job](https://github.com/zed-pkg/atto-ci/actions/runs/49475633663/job/152306403538).
All three CTest targets passed; each native guest lane executed 11 pinned
fixtures, 11 counted patterns, 124 interior-rest cases, 9 integer tuples,
and 11 heterogeneous scalar tuples. The production CLI also passed 26
negative admissions and one strict-isolation control. The two lanes are
repeat execution of the same corpus, not 332 unique cases. The Clang lane
failed at CMake configuration before guest execution because C and C++
compiler families differed. No Clang, broader profile, or other-backend
qualification is inferred. This receipt supersedes the pending execution
statements above only for the exact GCC scope.
