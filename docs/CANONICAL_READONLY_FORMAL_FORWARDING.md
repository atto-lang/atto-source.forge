# Explicit readonly formal forwarding (bounded Forge native profile)

The explicit `emit-readonly-asm` path accepts the two shared single-object
canonical source fixtures unchanged: all helper formals must have contiguous
`borrow! Data data` and the root owner must be explicitly borrowed unless
the existing opt-in borrow-default marker is present. Helpers can reborrow
their incoming readonly handle implicitly or explicitly; the emitted assembly
is identical. Checked left-to-right i64 +/- over fields of that same handle
uses overflow traps. No mutable loans, multiple objects, ownership transfer,
runtime heap, actor domain, dynamic dispatch or general compiler support is
added. Unmarked plain owner arguments and plain formals fail closed.

The test links and runs actual x86-64 guests, assembles ARM64 output (not
executed), checks direct branches and matching assembly, denies six invalid
variants before emission and traps arithmetic overflow. Shared multi-reader
and typed negative cases remain outside this bounded profile.
