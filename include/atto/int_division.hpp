#pragma once
// `/` on two integers of any width gives a double (atto-spec
// decisions/2026-12-31-int-division.md and
// decisions/2026-12-31-sized-integer-division.md). Forge has no
// floating-point lowering in its source front ends, so they refuse `/` and
// never truncate. Whole-number division is Integer.div_trunc(a, b).
namespace atto::forge {
#define ATTO_INT_DIVISION_REASON \
  "'/' on two integers gives a double, which this compiler does not support here; " \
  "use Integer.div_trunc(a, b) for whole-number division"
inline constexpr char int_division_reason[] = ATTO_INT_DIVISION_REASON;
inline constexpr char int_division_error[] = "E_INT_DIVISION: " ATTO_INT_DIVISION_REASON;
#undef ATTO_INT_DIVISION_REASON
}
