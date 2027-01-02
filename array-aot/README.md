# Dense Forge array AOT

This opt-in Linux x86-64 driver lowers the checked typed Atto IR directly
to SysV assembly. It shares the Rust frontend pinned in dense-forge.yml.
The standard oresforge CLI and the bounded assembly profile are unchanged.

```sh
bash array-aot/build.sh ../atto-source.rs /tmp/atto-forge-array
/tmp/atto-forge-array sample.atto -o Guest0.s
g++ -std=c++20 -O2 -Iarray-aot host.cpp array-aot/frame.cpp Guest0.s -o sample
```

Include frame.hpp in the host. Declare the generated entry as
`extern "C" std::int64_t atto_forge_array_0(oresforge::dense::Frame*) noexcept;`
and invoke it using `oresforge::dense::run(atto_forge_array_0, memory, capacity, &result)`.
Only invoke generated entries through run. The caller lends an exclusive
byte region of 0 through 1048576 bytes and a disjoint writable int64 result.
The region is zeroed before guest execution. It is reusable when run returns
and can contain scratch data. No references escape. Only success writes the
result. All inputs are compiled into the closed guest.

The restricted entry returns status 0 on success, 1 on integer overflow,
3 on bad capacity, missing pointers or storage exhaustion, 8 for a shift
count error and 10 for a bad array index. This guest profile requires
default IEEE round-to-nearest and masked FP exceptions. It uses distinct
SSE2 instructions with no contraction. The compiler checks arithmetic,
signed array indexes, call depth and cumulative guest stack, rejecting
unsupported operations. Allow at least 1 MiB of guest stack plus host and
runtime headroom. Recursion is unsupported.

## Reproduce

```sh
bash array-aot/test.sh ../atto-source.rs ../atto-tensor ../atto-autograd
```

Each accepted Atto source is compiled by both emitters. The existing suites
first check Wasm against independent numerical oracles. The static Forge
batch calls every accepted assembly entry twice, with unaligned storage and
guard bytes. It includes capacity, overflow, relocation and invalid index
tests. GCC and Clang assemble and link separate executables. A third build
instruments the native C++ support and caller with ASan and UBSan.
Handwritten assembly itself is outside sanitizer instrumentation.
