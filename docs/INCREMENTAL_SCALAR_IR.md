# Process-local Forge checked scalar IR reuse

The runtime-ABI session retains at most one successful source, checked scalar Program, target and assembly. Exact source in this fixed compiler profile may bypass parsing; changed source is always parsed and checked before any assembly reuse. Complete checked IR equality and identical target permit reuse across formatting changes. Target changes regenerate assembly. Cold requests parse and emit; invalid edits and failed emission preserve the prior generation. Retained payload (source, instruction vector payload, assembly) is limited to 4 MiB using subtraction and division guards; allocator capacity and overhead are not measured. No disk authority, package graph, arbitrary caller IR or zero-allocation guarantee. AArch64 assembly differential is not native hardware execution.

An explicit retained-payload budget from zero through 4 MiB is supported.
Zero retains no generation. Budget admission does not alter emitted assembly;
returned copies and temporary compiler allocations are outside this accounting.
