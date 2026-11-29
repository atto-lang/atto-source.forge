# Process-local Forge checked scalar IR reuse

Keep the existing runtime-ABI profile and exact assembly hit semantics.
On an architecture-only change, reuse the compiler-produced checked scalar
Program and regenerate assembly for the requested architecture. Cold requests
parse again; invalid edits do not replace prior results. Retain at most one
source, scalar instruction vector and assembly generation within 4 MiB
accounted payload. No external inputs or arbitrary caller IR, disk format,
package graph, ARM execution or complete ownership proof is claimed.
