#pragma once
// Host-only candidate; predecessor summaries are assumed sound.
// Not integrated with parser, checker, layout or native emission.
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
constexpr bool equal_join(Facts f, Mask fields) {
    return valid(f, fields) && f.must == f.may;
}
}
