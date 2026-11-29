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
