# Forge core-local scheduling acceptance (draft)

Use existing execution engine and planned shared reactor work, particularly legacy [#147](https://github.com/ores-truffle-oreslang/oreslang-source.forge/pull/147) and [#52](https://github.com/ores-truffle-oreslang/oreslang-source.forge/pull/52); compare against [Forge direct-AOT cost #193](https://github.com/atto-lang/atto-source.forge/pull/193). This is a measurement and safety gate, not a separate scheduler.

Compare local dispatch vs remote handoff vs bounded batch sizes under balanced and skewed actor placement. Preserve FIFO where promised, CONTROL priority and domain isolation. Stealing is eligible only for safe, non-affine work with no conflicting loan; untrusted work never crosses tenant boundaries. Bound remote queue count and bytes; record rejected admissions without silent loss.

Acceptance: exact-once completion and no stale generation delivery under forced migration, saturation and actor close; long compute workload yields at existing safe points; per-core allocations and remote handoffs measured. Run sealed guest AOT and JIT separately with identical fixtures and report p99/p99.9, RSS, CPU/request and work distribution. Host microbenchmarks cannot substitute for executed guest. No runtime modification in this proposal.
