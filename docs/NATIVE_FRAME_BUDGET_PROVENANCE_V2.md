# Native scalar frame budget: scoped provenance renewal

Historical proof source blob: f33514c3075a2de345c35c5592d84d6ab6ca60a9.
Audited current compiler blob: 171981ee3735392269b3d22bff90f93611f30c42 (candidate 95d1464a01aaa5b9edb2605945cd63d5843a3f5a).
The historical and current files have 2,513 and 2,740 lines respectively. This is not a trivial whole-file diff.

The audit compared the full frame emitter, outgoing allocation and release block, actual-count/binding span, slot offset methods, tail emitter, guarded artifact builder, and guarded public API directly against the old Git blob. All of those regions are byte-identical. Constants kInternalArgs=8, kEntryArgs=4, kMaxStackDepth=128 and guarded envelope node limit=256 remain the same. New qualified-provider assembly paths are outside the guarded scalar entry claim; do not extrapolate to them, the 512-node matcher profile, arbitrary native code, or total process stack. The guarded builder invokes the scalar frame emitter after the verified envelope check.

Retain original model blob 32330670d49323f985eaab1291fa6bb4534f7f38 and all 14 expected results. Add independent arithmetic obligations in native-frame-scope-v2.smt2, blob 15e24c0304ac0e6b8d8124b92158daa8b5109a7b: actual local libz3 replay yielded 4 UNSAT and 2 SAT. This concerns bounded integer arithmetic only. The amended workflow retains an exact full compiler-source pin, pins the current envelope, budget and adapter headers, and requires fresh compiler-linked envelope and guarded native guest regression execution, not merely a changed pin.

Prior candidate cf23034ea0187f466db3749585e30f159d7c9b72 passed guarded stack floor jobs 148362954603 and 148362955088 (GCC/Clang) in run 48320940548. These are historical receipts only. The amended candidate needs fresh material CI and independent review. No claim of full instruction-level refinement, measured host stack bounds, concurrency, or general compiler parity. No production emitter changes in this renewal.

## Renewal 2026-12-31: primitive spellings

Previous compiler blob: 504c6fefe10c3ebdacaceeaccfc69f68cdb733d8. Current: a2d762aa80d8b37be2ffe9055c493bd89168f5f9.

The whole diff is four lines, all in the parser: one include, the primitive spelling lookup where `next()` stores a token, a reserved-name check in `identifier()`, and an explicit `std::size_t` cast in the conditional-callee check that clang's `-Wsign-conversion -Werror` requires. The frame emitter, outgoing allocation and release, binding span, slot offsets, tail emitter, guarded builder and public API, and the constants listed above, are unchanged. No model or expected result changes.

## Renewal 2026-12-31: file-local modules (#1387)

Previous compiler blob: a2d762aa80d8b37be2ffe9055c493bd89168f5f9. Current: f7126e8390f5732f1cd9881ae55f57df92882002.

The whole diff is nine added lines and one changed line, all in the parser: an include of `compiler/module_names.hpp`, a member holding the name edits that `module_names::flatten` computes from the source, its initialization in the `Parser` constructor, and a lookup in `next()` that substitutes or skips a token at an edited position. The frame emitter, outgoing allocation and release, binding span, slot offsets, tail emitter, guarded builder and public API, and the constants listed above, are unchanged. No model or expected result changes. This audit covers the frame budget claim only; it does not review module name resolution itself.

## Renewal 2027-01-01: void, statement calls, routine and mtd

Previous compiler blob: f7126e8390f5732f1cd9881ae55f57df92882002. Current: a0248041e4b1089f0c3e9757fe27500b5629b558.

The diff changes the parser and the verifier. The parser lowers a method to an ordinary function, a receiver local to nothing, and a statement call to the existing `BindInt` node with value 1. The verifier accepts that value only on a call whose result nothing reads, and adds the rules for void functions. Three later entry checks also refuse void functions: the identity-wrapper pass, the direct profile and the qualified consumer. Everything from the interpreter through the emitter, up to the start of `verify`, is byte-identical to the previous blob. That covers the frame emitter, outgoing allocation and release, binding span, slot offsets and tail emitter. The guarded builder and the constants listed above are unchanged. No model or expected result changes. This audit covers the frame budget claim only.

## Renewal 2027-01-01: integer division spelling

Previous compiler blob: a0248041e4b1089f0c3e9757fe27500b5629b558. Current: 4064f235aa8832b794d704a2e847b757a0e146a2.

The diff changes the parser, the verifier and one include. The parser refuses `/` on two integers with `E_INT_DIVISION` and lowers `Integer.div_trunc(a, b)` to the existing checked `Div` node that `/` used to produce. The verifier checks that node with the other `Integer` intrinsics instead of with the arithmetic operators. Everything from the interpreter through the emitter, up to the start of `verify`, is byte-identical to the previous blob. That covers the frame emitter, outgoing allocation and release, binding span, slot offsets and tail emitter. The guarded builder and the constants listed above are unchanged. No model or expected result changes. This audit covers the frame budget claim only.

## Renewal 2027-01-01: `fi` ends every value `if`

Previous compiler blob: 4064f235aa8832b794d704a2e847b757a0e146a2. Current: d713b6b45a5f6ebb7398ef8d3e266c8dea4f65b7.

The whole diff is in two parser functions, `value_arm` and `expr`. A two-arm value `if` could leave out `fi`; it is now required, as for the other forms. Everything after `expr` up to the end of the file is byte-identical to the previous blob, which covers the frame emitter, outgoing allocation and release, binding span, slot offsets, tail emitter and guarded builder. The constants listed above are unchanged. No model or expected result changes. This audit covers the frame budget claim only.
