# Native scalar frame budget: scoped provenance renewal

Historical proof source blob: f33514c3075a2de345c35c5592d84d6ab6ca60a9.
Audited current compiler blob: 171981ee3735392269b3d22bff90f93611f30c42 (candidate 95d1464a01aaa5b9edb2605945cd63d5843a3f5a).
The historical and current files have 2,513 and 2,740 lines respectively. This is not a trivial whole-file diff.

The audit compared the full frame emitter, outgoing allocation and release block, actual-count/binding span, slot offset methods, tail emitter, guarded artifact builder, and guarded public API directly against the old Git blob. All of those regions are byte-identical. Constants kInternalArgs=8, kEntryArgs=4, kMaxStackDepth=128 and guarded envelope node limit=256 remain the same. New qualified-provider assembly paths are outside the guarded scalar entry claim; do not extrapolate to them, the 512-node matcher profile, arbitrary native code, or total process stack. The guarded builder invokes the scalar frame emitter after the verified envelope check.

Retain original model blob 32330670d49323f985eaab1291fa6bb4534f7f38 and all 14 expected results. Add independent arithmetic obligations in native-frame-scope-v2.smt2, blob 15e24c0304ac0e6b8d8124b92158daa8b5109a7b: actual local libz3 replay yielded 4 UNSAT and 2 SAT. This concerns bounded integer arithmetic only. The amended workflow retains an exact full compiler-source pin, pins the current envelope, budget and adapter headers, and requires fresh compiler-linked envelope and guarded native guest regression execution, not merely a changed pin.

Prior candidate cf23034ea0187f466db3749585e30f159d7c9b72 passed guarded stack floor jobs 148362954603 and 148362955088 (GCC/Clang) in run 48320940548. These are historical receipts only. The amended candidate needs fresh material CI and independent review. No claim of full instruction-level refinement, measured host stack bounds, concurrency, or general compiler parity. No production emitter changes in this renewal.
