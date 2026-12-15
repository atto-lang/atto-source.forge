#pragma once
// Shared initialization facts; predecessor summaries must be sound.
// The closed placement parser consumes only exact, straight-line facts.
#include <array>
#include <cstdint>
#include <limits>
namespace oresforge::constructor_init {
using Mask = std::uint64_t;
struct Facts { Mask must; Mask may; };
constexpr bool valid(Facts f, Mask fields) {
    return (f.must & ~f.may) == 0 && (f.may & ~fields) == 0;
}
constexpr bool join(unsigned count, Mask entry, const std::array<Mask, 3>& paths, Facts& out) {
    if (count == 0 || count > 64) return false;
    const Mask fields = count == 64 ? std::numeric_limits<Mask>::max() : (Mask{1} << count) - 1;
    if ((entry & ~fields) != 0) return false;
    for (Mask p : paths) if ((p & ~fields) != 0 || (entry & ~p) != 0) return false;
    out = {paths[0] & paths[1] & paths[2], paths[0] | paths[1] | paths[2]};
    return true;
}
constexpr bool read(Facts f, Mask fields, Mask query) {
    return valid(f, fields) && (query & ~f.must) == 0;
}
constexpr bool fresh_write(Facts f, Mask fields, Mask query, Facts& out) {
    if (!valid(f, fields) || (query & ~fields) != 0 || (query & f.may) != 0) return false;
    out = {f.must | query, f.may | query};
    return true;
}
// Merge reachable abstract predecessors without treating a maybe-initialized
// slot as definitely initialized. Unreachable edges must be removed upstream.
constexpr bool merge(Facts a, Facts b, Mask fields, Facts& out) {
    if (!valid(a, fields) || !valid(b, fields)) return false;
    out = {a.must & b.must, a.may | b.may};
    return true;
}
// Agreement is not completion: equal empty predecessor states cannot publish.
// Exactly-once writes remain the obligation of fresh_write and sound inputs.
constexpr bool complete(Facts f, Mask fields) {
    return valid(f, fields) && f.must == fields;
}
constexpr bool equal_join(Facts f, Mask fields) {
    return valid(f, fields) && f.must == f.may;
}
}
