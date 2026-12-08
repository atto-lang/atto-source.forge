# Experimental Forge native stack-floor admission v1

`oresforge emit-stack-guarded-call-asm-v1 x86_64 input.atto` emits only the guarded public symbol for the verified scalar `main(): int` profile. Other public native callable entrypoints are absent in this artifact. C ABI:

```c
struct outcome { int64_t value; uint64_t tag, effect; };
int oresforge_entry_stack_checked_v1(struct outcome *out, uintptr_t usable_stack_floor);
```

The trusted host derives the usable floor from the *current physical carrier's* stack mapping, excludes guard pages and host/signal reserve, and supplies a valid output pointer. The assembly checks nonzero pointers, unsigned stack address ordering and available bytes against the exact verified module's conservative call-graph envelope, before allocating any guest frame. Return 1 means denial and no output write; return 0 means execution with the existing scalar outcome ABI. The conservative estimate includes the legacy wrapper allowance, so checking it from entry RSP is deliberately conservative. There is no fallback to the old unguarded entry.

This is opt-in, x86-64 SysV only; Linux pthread integration tests exercise a 64 KiB carrier and exact boundary denials at O0/O2. It does **not** establish OS isolation, verify the supplied floor or output pointer's provenance, bound host stack/signal use, contain arbitrary assembly or SIGILL from the existing depth guard, meter lifetime CPU, or implement actor-owned execution stacks. A dishonest host can supply a false floor; do not expose this authority to guest code. Untrusted native code still requires separate isolation and fail-stop containment. Existing emitters and ABIs remain unchanged.
