# Native timer lifecycle host qualification

Opt-in host component port, not linked into Forge's production scheduler. The three runtime source blobs and existing noalloc test are identical to LLVM at 27a338d51641108b46ff56d2a276f10c949feefb. Keep them synchronized with the upstream timer contract; do not introduce a second algorithm.

Local Linux x86-64 qualification: exact source blobs, GCC optimized and Clang ASan/UBSan, each 100,000 lifecycle cycles and all six single-calloc failure points, no measured post-init calloc/free, balanced final allocations. Existing noalloc regression separately passed in both configurations. The linker wrappers measure linked-object references, not prebuilt shared-library internals. No full compiler, scheduler, guest or GC certification.

Source hashes:
- shared/oreslang/runtime/NativeTimerWheel.c: 63868d8dd42e2410a2b9eed73e9cad1ab5f77392
- shared/oreslang/runtime/NativeTimerWheel.h: 47b79d6633563ac969e8c99f20c5c99527054f0e
- shared/oreslang/runtime/NativeTimerWheelImpl.inc: ce5b38352e76e63f66e31ad5519439af57c4a586
- verification/native_timer_wheel_noalloc_test.c: d8d745c399c9f6eaa345561cd7bb8d5af80d9816
- verification/native_timer_wheel_lifecycle_test.c: d2bb6b939df1da7268afbf83f679f385d0511262
