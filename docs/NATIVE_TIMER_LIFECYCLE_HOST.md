# Native timer lifecycle host qualification

Opt-in host component port, not linked into Forge's production scheduler. The original timer lifecycle port was based on LLVM at 27a338d51641108b46ff56d2a276f10c949feefb; the current header and implementation additionally incorporate caller-provided storage. Keep them synchronized with the upstream timer contract; do not introduce a second algorithm.

Local Linux x86-64 qualification: exact source blobs, GCC optimized and Clang ASan/UBSan, each 100,000 lifecycle cycles and all six single-calloc failure points, no measured post-init calloc/free, balanced final allocations. Existing noalloc regression separately passed in both configurations. The linker wrappers measure linked-object references, not prebuilt shared-library internals. No full compiler, scheduler, guest or GC certification.

Source hashes:
- shared/oreslang/runtime/NativeTimerWheel.c: 63868d8dd42e2410a2b9eed73e9cad1ab5f77392
- shared/oreslang/runtime/NativeTimerWheel.h: 150fd48fc92bec2af9a8dcb0bf5ff6e4f65ba035
- shared/oreslang/runtime/NativeTimerWheelImpl.inc: 96bc0f92de2a48b51caa40d3e360517d16a1486c
- verification/native_timer_wheel_noalloc_test.c: d8d745c399c9f6eaa345561cd7bb8d5af80d9816
- verification/native_timer_wheel_lifecycle_test.c: d2bb6b939df1da7268afbf83f679f385d0511262

- verification/native_timer_wheel_storage_test.c: f690f7a202ee9f45409a2ef1be2a1862e84cbf12
- verification/native_timer_wheel_refinement_test.c: 7dc379da51d9d83cc348ab1159f9df566f117eb9

Hosted receipt on ab3e61a10c08374d01207fa75bc774c1def18e39: https://github.com/atto-lang/atto-source.forge/actions/runs/46744446097. Both configurations passed 597,870 bounded transitions and 531,441 terminal histories; this is not an unbounded proof. Borrowed storage alignment, size, nonoverlap and lifetime remain caller preconditions.
