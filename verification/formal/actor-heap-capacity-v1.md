# Fixed-capacity actor heap allocation evidence

The actual C scalar heap is linked into a native test executable. GNU linker
wraps count malloc/calloc/realloc/free references from the linked translation
units. Positive controls verify all four counters. One calloc at construction,
zero allocation/free during admitted turns, and exactly one free after
retirement and final loan release are required. The test exercises 16,384
two-turn cycles, all 64 shared loan entries, exclusive write loans and fixed
fields. The test is not an end-to-end guest allocation proof, does not count
allocations inside shared libraries, and does not establish hard real-time
latency or concurrent actor access.

The companion SMT model is an abstract scratch bump-capacity and retirement
protocol with loans treated as an invariant input, not a proof of loan issuance,
pointer lifetime, allocator implementation, or concurrent reclamation.
Eight UNSAT obligations and three SAT weakening witnesses are expected.
The scratch model describes the fixed-capacity design, not the C scalar heap's
specific API (the latter does not expose scratch storage).
