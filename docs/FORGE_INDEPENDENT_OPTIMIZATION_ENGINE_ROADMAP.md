# Forge independent optimization engine roadmap

**Status: DRAFT architecture and staged research plan.** This roadmap identifies the engine Forge should grow into. It does not assert that planned IRs, JIT tiers, data-layout search, or performance advantages are already implemented.

## 1. Backend charter

Forge is Atto's **independent native compiler engine** and the primary environment for compiler-architecture research. Its differentiator is direct control over optimization IR, data representation, instruction selection, scheduling, AOT/JIT policy, and actor-aware execution.

Forge must earn any claim of outperforming LLVM or Cranelift with reproducible, workload-representative results. Independence is not itself a performance result.

## 2. Build on existing work

Do not duplicate or bypass existing work:
- [Shared reactor / SoA validation](SHARED_REACTOR_SOA_VALIDATION.md) provides host-level SoA and scheduler experiments, with explicit limits on what those tests prove.
- [Reactor core locality](reactor-core-locality-v1.md) defines locality measurement and safety constraints.
- [Wrapper flattening](WRAPPER_FLATTENING_V1.md) defines logical type semantics that physical flattening must preserve.
- Existing actor arena, ownership, incremental compilation, and native AOT contracts remain authoritative for their respective subsystems.

A host microbenchmark, a planner, a design document, or a focused helper is not evidence of complete source compilation or production guest execution.

## 3. Proposed multi-level IR

Forge should maintain distinct representations with explicit lowering boundaries:

1. **Typed Atto HIR:** source constructs, nominal and structural types, ADTs, ownership, effects, actor boundaries, and ABI constraints.
2. **Forge optimization IR:** SSA/control-flow graph plus memory/effect tokens, alias/escape/lifetime facts, layout candidates, loop regions, vector shapes, and profile annotations.
3. **Forge machine IR:** target instructions or instruction-selection patterns, virtual registers, explicit memory operands, scheduling dependencies, and calling-convention constraints.
4. **Encoded artifact:** relocatable object or executable output with symbol/relocation validation and provenance.

Do not erase ownership/effect/layout constraints before the passes that need them. Every lowering boundary must either preserve a fact, discharge it with a proof, or explicitly invalidate it.

## 4. Optimization research workstreams

### A. Equality saturation and extraction

Use bounded e-graph regions for expression and selected loop-kernel optimization. Define rewrite preconditions tied to Atto arithmetic semantics; node, time, and memory budgets; deterministic extraction; target-aware cost dimensions (latency, throughput, register pressure, code size, memory traffic); and explicit treatment of floating-point reassociation, NaNs, signed zero, overflow, and trapping operations.

Equality saturation must not become an unbounded compiler phase or silently apply transformations that change observable numeric behavior.

### B. Physical data-layout search

Build on existing planners and SoA evidence. Explore logical-record representations:
- AoS for object-major access.
- SoA for field-major/vector workloads.
- AoSoA for bounded SIMD/cache tiles.
- Flattened value arrays.
- Hot/cold field splitting.
- Padding/alignment and cache-line separation where false sharing is demonstrated.

The search should use access summaries and profile evidence, but layout choice must be fixed for a compiled artifact. No mutation of live object layouts from runtime observations without a separately proved migration protocol and quiescent ownership boundary.

Respect externally visible ABI, FFI, serialization, shared-memory, device, and memory-mapped layouts. Logical type equality must not depend on physical representation.

### C. Loop and vector optimization

Implement loop canonicalization, dependence analysis, legal interchange/fusion/fission, tiling, unrolling, vectorization, tail handling, and optional prefetching. Every transformation must respect alias proofs, bounds, checked arithmetic, effects, and actor suspension points.

### D. Native code quality

Research instruction selection, scheduling, register allocation, spill minimization, branch layout, code-size control, and target-specific cost models for supported ISAs. Keep target-specific logic behind explicit target descriptions and tests.

### E. Profile-guided and adaptive compilation

Start with offline profile-guided AOT:
- Collect stable hotness/call-site/branch and memory-access summaries.
- Bind profiles to source, compiler, target, ABI, and workload version.
- Specialize only profitable hot paths.
- Retain a generic fallback.

Optional JIT/recompilation is a later tier. It requires bounded compilation queues, code-cache quotas, executable-memory policy, generation-safe invalidation, safepoints, and no cross-tenant code/data leakage. Hard-real-time profiles must prohibit unbounded compile work and unpredictable deoptimization in the real-time execution path.

### F. Actor-aware placement and locality

Use actor ownership as an input to placement and memory locality, not as permission to violate scheduling guarantees. Preserve FIFO and CONTROL priority contracts, tenant isolation, borrow safety, and fair CPU progress. Measure local dispatch, remote handoff, batching, NUMA placement, cache misses, and p99/p99.9 latency separately.

## 5. Cost model and optimization search

A Forge cost model must not reduce performance to instruction count. At minimum it should account for critical-path latency and operation throughput; register pressure and expected spills; code size and instruction-cache pressure; data footprint, cache-line utilization, and memory traffic; branch behavior and memory-level parallelism; compile-time cost and code-cache pressure; and energy where reliable counters exist.

Use static estimates for pruning and measured profiles for calibration. Preserve the chosen model, measurement corpus, target CPU, and confidence/uncertainty with benchmark results. ML may rank candidates; it may not certify semantic correctness.

## 6. Formal validation

- Differentially compare Forge output with shared reference semantics and LLVM/Cranelift for common supported fixtures.
- Add translation validation at HIR-to-optimization-IR and optimization-IR-to-machine-IR boundaries.
- Use SMT for arithmetic, bounds, alias, and layout equivalence obligations.
- Use Lean or another proof assistant for reusable transformation lemmas where tractable.
- Use model checking for runtime code-cache generation, actor migration, safepoints, and invalidation protocols.
- Reject unproved alias/noalias, alignment, dereferenceability, and exclusivity claims.

Formal results must identify assumptions, supported source subset, exact compiler revision, and the property actually proved.

## 7. Benchmark and acceptance protocol

Maintain three tiers:
1. Compiler microbenchmarks: pass time, compile time, code size, cache hit rate.
2. Kernel benchmarks: scalar/vector arithmetic, loop nests, AoS/SoA/AoSoA, pointer chasing, memory bandwidth, branches, calls, allocation.
3. Application benchmarks: actor pipelines, request handling, data processing, and representative end-to-end programs.

Compare Forge against Cranelift and LLVM using the same source, inputs, semantic options, target ISA/features, and system state. Use repeated runs, pinning where appropriate, report medians and dispersion, and archive raw data. Publish regressions as well as wins. Do not claim one backend is faster based on a different workload or build configuration.

## 8. Staged delivery

1. Freeze and document current Forge IR and source-to-machine pipeline.
2. Add stable machine-readable benchmark corpus and compiler-pass instrumentation.
3. Land bounded SSA canonicalization and scalar optimization with differential fixtures.
4. Prototype e-graph optimization behind a feature flag and hard budgets.
5. Extend existing layout planning to explicit AoS/SoA/AoSoA candidate scoring and native access lowering.
6. Implement dependence-checked loop transforms and SIMD lowering.
7. Improve register allocation, scheduling, and target-specific cost models.
8. Add offline PGO and reproducible specialization.
9. Only then evaluate optional JIT tiers, code cache, and adaptive actor specialization.
10. Promote only measured, validated wins into default profiles.

## 9. Required profile boundaries

- Debug: fast compile and inspectable artifacts.
- Balanced: bounded optimizations with predictable resource use.
- Release: measured native optimization.
- Research: experimental passes, e-graphs, layout search, and ML ranking.
- Realtime: sealed AOT, bounded compile-time work, no runtime JIT/deoptimization.
- JIT: explicit opt-in host policy with code-cache and tenant quotas.

## Acceptance checklist

- [ ] Current Forge implementation inventory distinguishes implemented, partial, host-only, design-only, and unsupported.
- [ ] IR boundaries and invariants documented.
- [ ] Existing SoA, locality, flattening, actor, and cache work integrated rather than duplicated.
- [ ] E-graph and layout search have deterministic budgets.
- [ ] Physical layouts preserve logical semantics and ABI boundaries.
- [ ] Formal/differential validation gates are defined per transformation.
- [ ] Benchmarks compare exact equivalent workloads against LLVM and Cranelift.
- [ ] No claims of superiority without repeatable measured evidence.
